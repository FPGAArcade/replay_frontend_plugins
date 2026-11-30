///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Mesen2 Shared Components - Common code for all Mesen2-based core plugins
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <replay/core_abi.h>

#include "Core/Shared/Audio/SoundMixer.h"
#include "Core/Shared/BaseControlDevice.h"
#include "Core/Shared/BaseControlManager.h"
#include "Core/Shared/Emulator.h"
#include "Core/Shared/EmuSettings.h"
#include "Core/Shared/Interfaces/IInputProvider.h"
#include "Core/Shared/SettingTypes.h"
#include "Core/Shared/TimingInfo.h"
#include "Core/Shared/Video/VideoRenderer.h"
#include "Utilities/FolderUtilities.h"
#include "Utilities/SimpleLock.h"
#include "Utilities/VirtualFile.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <vector>

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Host logging helper via "replay.log.v1"

struct Mesen2Log {
    const RpHost* host = nullptr;
    const RpLogServiceV1* service = nullptr;

    static Mesen2Log from_host(const RpHost* host) {
        const RpLogServiceV1* svc = (const RpLogServiceV1*)rp_host_get_service(host, RP_LOG_SERVICE_V1);
        if (!svc || svc->size < (uint32_t)sizeof(RpLogServiceV1)) {
            svc = nullptr;
        }
        return { host, svc };
    }

    void write(RpLogLevel level, const char* fmt, ...) const {
        if (!host || !fmt) {
            return;
        }
        if (!service || !service->log) {
            return;
        }
        char buf[512];
        va_list args;
        va_start(args, fmt);
        int n = vsnprintf(buf, sizeof(buf), fmt, args);
        va_end(args);
        if (n <= 0) {
            return;
        }
        uint64_t len = (uint64_t)n < sizeof(buf) ? (uint64_t)n : (uint64_t)(sizeof(buf) - 1);
        service->log(host->ctx, (uint32_t)level, buf, len);
    }
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// FrameCaptureRenderer - Captures rendered XRGB8888 frames from Mesen2

class Mesen2FrameCaptureRenderer : public IRenderingDevice {
  public:
    Mesen2FrameCaptureRenderer(Emulator* emu, uint32_t default_width, uint32_t default_height)
        : _emu(emu), _writeWidth(default_width), _writeHeight(default_height), _readWidth(default_width),
          _readHeight(default_height) {
        _writeBuffer.resize((size_t)default_width * default_height, 0);
        _readBuffer.resize((size_t)default_width * default_height, 0);
        _emu->GetVideoRenderer()->RegisterRenderingDevice(this);
    }

    ~Mesen2FrameCaptureRenderer() override {}

    void UpdateFrame(RenderedFrame& frame) override {
        size_t frameSize = (size_t)frame.Width * frame.Height;
        auto lock = _frameLock.AcquireSafe();
        if (_writeBuffer.size() < frameSize) {
            _writeBuffer.resize(frameSize);
        }
        // Mesen2 outputs native uint32_t 0xAARRGGBB which matches RP_CORE_PIXEL_XRGB8888.
        memcpy(_writeBuffer.data(), frame.FrameBuffer, frameSize * sizeof(uint32_t));
        _writeWidth = frame.Width;
        _writeHeight = frame.Height;
        _newFrameReady = true;
    }

    void ClearFrame() override {
        auto lock = _frameLock.AcquireSafe();
        size_t frameSize = (size_t)_writeWidth * _writeHeight;
        _writeBuffer.assign(frameSize, 0);
        _newFrameReady = true;
    }

    void Render(RenderSurfaceInfo& emuHud, RenderSurfaceInfo& scriptHud) override {
        (void)emuHud;
        (void)scriptHud;
    }

    void Reset() override {}

    void SetExclusiveFullscreenMode(bool fullscreen, void* windowHandle) override {
        (void)fullscreen;
        (void)windowHandle;
    }

    const uint32_t* SwapAndGetFrameBuffer() {
        auto lock = _frameLock.AcquireSafe();
        if (_newFrameReady) {
            std::swap(_readBuffer, _writeBuffer);
            _readWidth = _writeWidth;
            _readHeight = _writeHeight;
            _newFrameReady = false;
        }
        return _readBuffer.data();
    }

    uint32_t GetFrameWidth() const {
        return _readWidth;
    }
    uint32_t GetFrameHeight() const {
        return _readHeight;
    }

  private:
    Emulator* _emu;
    SimpleLock _frameLock;
    std::vector<uint32_t> _writeBuffer;
    std::vector<uint32_t> _readBuffer;
    uint32_t _writeWidth;
    uint32_t _writeHeight;
    uint32_t _readWidth;
    uint32_t _readHeight;
    bool _newFrameReady = false;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Mesen2AudioCaptureDevice - Captures audio samples from Mesen2 for the frontend

class Mesen2AudioCaptureDevice : public IAudioDevice {
  public:
    static constexpr uint32_t MAX_SAMPLES_PER_FRAME = 2048;

    Mesen2AudioCaptureDevice() {
        _writeBuffer.reserve(MAX_SAMPLES_PER_FRAME * 2);
        _readBuffer.reserve(MAX_SAMPLES_PER_FRAME * 2);
    }

    void PlayBuffer(int16_t* buffer, uint32_t sampleCount, uint32_t sampleRate, bool isStereo) override {
        (void)sampleRate;

        auto lock = _audioLock.AcquireSafe();
        uint32_t outputSamples = sampleCount * 2;
        if (_writeBuffer.size() + outputSamples > MAX_SAMPLES_PER_FRAME * 4) {
            _writeBuffer.clear();
        }
        appendSamples(buffer, sampleCount, isStereo);
    }

    void Stop() override {
        // Only clear _writeBuffer: _readBuffer is owned by the frontend thread between SwapBuffers() calls.
        auto lock = _audioLock.AcquireSafe();
        _writeBuffer.clear();
    }

    void Pause() override {}

    void ProcessEndOfFrame() override {
        // SoundMixer invokes this after every PlayBuffer(); buffers are swapped explicitly in mesen2_run_frame().
    }

    std::string GetAvailableDevices() override {
        return "";
    }

    void SetAudioDevice(std::string deviceName) override {
        (void)deviceName;
    }

    AudioStatistics GetStatistics() override {
        return {};
    }

    void SwapBuffers() {
        auto lock = _audioLock.AcquireSafe();
        std::swap(_readBuffer, _writeBuffer);
        _writeBuffer.clear();
    }

    const float* GetAudioBuffer() const {
        return _readBuffer.empty() ? nullptr : _readBuffer.data();
    }

    uint32_t GetAudioFrameCount() const {
        return static_cast<uint32_t>(_readBuffer.size() / 2);
    }

  private:
    void appendSamples(const int16_t* buffer, uint32_t sampleCount, bool isStereo) {
        if (isStereo) {
            for (uint32_t i = 0; i < sampleCount * 2; i++) {
                _writeBuffer.push_back(static_cast<float>(buffer[i]) / 32768.0f);
            }
            return;
        }
        for (uint32_t i = 0; i < sampleCount; i++) {
            float sample = static_cast<float>(buffer[i]) / 32768.0f;
            _writeBuffer.push_back(sample);
            _writeBuffer.push_back(sample);
        }
    }

    SimpleLock _audioLock;
    std::vector<float> _writeBuffer;
    std::vector<float> _readBuffer;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Mesen2InputProvider - Maps RpCoreInputState to Mesen2 controller input

struct Mesen2ButtonMap {
    uint8_t bit;
    RpCoreDigitalAction action;
};

struct Mesen2ButtonTable {
    const Mesen2ButtonMap* entries;
    size_t count;
};

inline Mesen2ButtonTable mesen2_button_table(ConsoleType console_type) {
    static constexpr Mesen2ButtonMap kNesGb[] = {
        { 0, RP_CORE_DIGITAL_UP },        { 1, RP_CORE_DIGITAL_DOWN },   { 2, RP_CORE_DIGITAL_LEFT },
        { 3, RP_CORE_DIGITAL_RIGHT },     { 4, RP_CORE_DIGITAL_START },  { 5, RP_CORE_DIGITAL_SELECT },
        { 6, RP_CORE_DIGITAL_SECONDARY }, { 7, RP_CORE_DIGITAL_ACTION },
    };
    static constexpr Mesen2ButtonMap kSnes[] = {
        { 0, RP_CORE_DIGITAL_ACTION }, { 1, RP_CORE_DIGITAL_SECONDARY },  { 2, RP_CORE_DIGITAL_THIRD },
        { 3, RP_CORE_DIGITAL_FOURTH }, { 4, RP_CORE_DIGITAL_SHOULDER_L }, { 5, RP_CORE_DIGITAL_SHOULDER_R },
        { 6, RP_CORE_DIGITAL_SELECT }, { 7, RP_CORE_DIGITAL_START },      { 8, RP_CORE_DIGITAL_UP },
        { 9, RP_CORE_DIGITAL_DOWN },   { 10, RP_CORE_DIGITAL_LEFT },      { 11, RP_CORE_DIGITAL_RIGHT },
    };
    static constexpr Mesen2ButtonMap kGba[] = {
        { 0, RP_CORE_DIGITAL_UP },         { 1, RP_CORE_DIGITAL_DOWN },   { 2, RP_CORE_DIGITAL_LEFT },
        { 3, RP_CORE_DIGITAL_RIGHT },      { 4, RP_CORE_DIGITAL_START },  { 5, RP_CORE_DIGITAL_SELECT },
        { 6, RP_CORE_DIGITAL_SECONDARY },  { 7, RP_CORE_DIGITAL_ACTION }, { 8, RP_CORE_DIGITAL_SHOULDER_L },
        { 9, RP_CORE_DIGITAL_SHOULDER_R },
    };
    static constexpr Mesen2ButtonMap kSms[] = {
        { 0, RP_CORE_DIGITAL_UP },    { 1, RP_CORE_DIGITAL_DOWN },      { 2, RP_CORE_DIGITAL_LEFT },
        { 3, RP_CORE_DIGITAL_RIGHT }, { 4, RP_CORE_DIGITAL_SECONDARY }, { 5, RP_CORE_DIGITAL_ACTION },
        { 6, RP_CORE_DIGITAL_START },
    };
    static constexpr Mesen2ButtonMap kPce[] = {
        { 0, RP_CORE_DIGITAL_UP },     { 1, RP_CORE_DIGITAL_DOWN },      { 2, RP_CORE_DIGITAL_LEFT },
        { 3, RP_CORE_DIGITAL_RIGHT },  { 4, RP_CORE_DIGITAL_SELECT },    { 5, RP_CORE_DIGITAL_START },
        { 6, RP_CORE_DIGITAL_ACTION }, { 7, RP_CORE_DIGITAL_SECONDARY },
    };
    static constexpr Mesen2ButtonMap kWs[] = {
        { 0, RP_CORE_DIGITAL_UP },         { 1, RP_CORE_DIGITAL_DOWN },       { 2, RP_CORE_DIGITAL_LEFT },
        { 3, RP_CORE_DIGITAL_RIGHT },      { 4, RP_CORE_DIGITAL_FOURTH },     { 5, RP_CORE_DIGITAL_THIRD },
        { 6, RP_CORE_DIGITAL_SHOULDER_L }, { 7, RP_CORE_DIGITAL_SHOULDER_R }, { 8, RP_CORE_DIGITAL_SELECT },
        { 9, RP_CORE_DIGITAL_START },      { 10, RP_CORE_DIGITAL_SECONDARY }, { 11, RP_CORE_DIGITAL_ACTION },
    };

    struct ConsoleTable {
        ConsoleType type;
        const Mesen2ButtonMap* entries;
        size_t count;
    };
    static constexpr ConsoleTable kTables[] = {
        { ConsoleType::Nes, kNesGb, sizeof(kNesGb) / sizeof(kNesGb[0]) },
        { ConsoleType::Gameboy, kNesGb, sizeof(kNesGb) / sizeof(kNesGb[0]) },
        { ConsoleType::Snes, kSnes, sizeof(kSnes) / sizeof(kSnes[0]) },
        { ConsoleType::Gba, kGba, sizeof(kGba) / sizeof(kGba[0]) },
        { ConsoleType::Sms, kSms, sizeof(kSms) / sizeof(kSms[0]) },
        { ConsoleType::PcEngine, kPce, sizeof(kPce) / sizeof(kPce[0]) },
        { ConsoleType::Ws, kWs, sizeof(kWs) / sizeof(kWs[0]) },
    };

    for (const ConsoleTable& entry : kTables) {
        if (entry.type == console_type) {
            return { entry.entries, entry.count };
        }
    }
    return { nullptr, 0 };
}

class Mesen2InputProvider : public IInputProvider {
  public:
    Mesen2InputProvider(Emulator* emu, ConsoleType console_type) : _emu(emu), _consoleType(console_type) {
        _emu->RegisterInputProvider(this);
    }

    virtual ~Mesen2InputProvider() {
        _emu->UnregisterInputProvider(this);
    }

    void SetInputState(const RpCoreInputState* input) {
        if (!input) {
            return;
        }
        auto lock = _inputLock.AcquireSafe();
        _input = *input;
    }

    bool SetInput(BaseControlDevice* device) override {
        if (!device) {
            return false;
        }
        uint8_t port = device->GetPort();
        if (port >= RP_CORE_MAX_PORTS) {
            return false;
        }
        Mesen2ButtonTable table = mesen2_button_table(_consoleType);
        if (!table.entries) {
            return false;
        }
        std::optional<RpCorePortInput> portInput = snapshotPort(port);
        if (!portInput) {
            return false;
        }

        device->ClearState();
        for (size_t i = 0; i < table.count; i++) {
            device->SetBitValue(table.entries[i].bit, portInput->digital[table.entries[i].action]);
        }
        return true;
    }

  private:
    std::optional<RpCorePortInput> snapshotPort(uint8_t port) {
        auto lock = _inputLock.AcquireSafe();
        if (!_input) {
            return std::nullopt;
        }
        return _input->ports[port];
    }

    Emulator* _emu;
    ConsoleType _consoleType;
    SimpleLock _inputLock;
    std::optional<RpCoreInputState> _input;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Mesen2SystemInfo - System-specific configuration for each console type

struct Mesen2SystemInfo {
    const char* emu_name;
    const char* system_name;
    const char* extensions;
    bool requires_bios;
    uint32_t default_width;
    uint32_t default_height;
    float default_fps;
    CpuType cpu_type;
    uint32_t visible_x;
    uint32_t visible_y;
    uint32_t visible_width;
    uint32_t visible_height;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Mesen2CoreBase - Common state for all Mesen2-based cores

struct Mesen2CoreBase {
    Mesen2Log log;
    std::unique_ptr<Emulator> emulator;
    std::unique_ptr<Mesen2FrameCaptureRenderer> renderer;
    std::unique_ptr<Mesen2AudioCaptureDevice> audioDevice;
    std::unique_ptr<Mesen2InputProvider> inputProvider;
    RpCoreState state = RP_CORE_STATE_IDLE;
    RpCoreVideoSpec video_spec = {};
    std::string rom_path;
    CpuType cpu_type = CpuType::Nes;
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Common helper functions for Mesen2 cores

inline void mesen2_destroy_core(Mesen2CoreBase* core, const char* log_name) {
    if (!core) {
        return;
    }

    core->log.write(RP_LOG_INFO, "Destroying Mesen2 %s core", log_name);

    if (core->emulator) {
        core->inputProvider.reset();
        core->emulator->Stop(false);
        core->emulator->Release();
        core->renderer.reset();
        core->audioDevice.reset();
        core->emulator.reset();
    }

    delete core;
}

inline RpCoreVideoSpec mesen2_default_video_spec(const Mesen2SystemInfo& info) {
    RpCoreVideoSpec spec = {};
    spec.width = info.default_width;
    spec.height = info.default_height;
    spec.pixel_format = RP_CORE_PIXEL_XRGB8888;
    spec.fps = info.default_fps;
    spec.visible_x = info.visible_x;
    spec.visible_y = info.visible_y;
    spec.visible_width = info.visible_width;
    spec.visible_height = info.visible_height;
    return spec;
}

inline void mesen2_configure_audio_and_ports(EmuSettings* settings) {
    // NES, SMS, and ColecoVision default channel volumes to 0 in Mesen2.
    // Plug in standard NES controllers on both ports (default is ControllerType::None).
    NesConfig nesConfig = settings->GetNesConfig();
    nesConfig.Port1.Type = ControllerType::NesController;
    nesConfig.Port2.Type = ControllerType::NesController;
    for (int i = 0; i < 11; i++) {
        nesConfig.ChannelVolumes[i] = 100;
        nesConfig.ChannelPanning[i] = 0;
    }
    settings->SetNesConfig(nesConfig);

    SmsConfig smsConfig = settings->GetSmsConfig();
    for (int i = 0; i < 4; i++) {
        smsConfig.ChannelVolumes[i] = 100;
    }
    settings->SetSmsConfig(smsConfig);

    CvConfig cvConfig = settings->GetCvConfig();
    for (int i = 0; i < 4; i++) {
        cvConfig.ChannelVolumes[i] = 100;
    }
    settings->SetCvConfig(cvConfig);
}

inline void mesen2_configure_gba_bios(EmuSettings* settings, const Mesen2Log& log) {
    std::string firmwarePath = FolderUtilities::CombinePath(FolderUtilities::GetFirmwareFolder(), "gba_bios.bin");
    VirtualFile biosFile(firmwarePath);
    if (!biosFile.IsValid() || biosFile.GetSize() != 0x4000) {
        log.write(RP_LOG_INFO, "GBA BIOS not found, enabling SkipBootScreen");
        GbaConfig gbaConfig = settings->GetGbaConfig();
        gbaConfig.SkipBootScreen = true;
        settings->SetGbaConfig(gbaConfig);
    }
}

inline void mesen2_set_home_folder() {
    const char* home = getenv("HOME");
    if (!home) {
        return;
    }
    char mesen_home[512];
    snprintf(mesen_home, sizeof(mesen_home), "%s/.replay2/system/mesen2", home);
    FolderUtilities::SetHomeFolder(mesen_home);
}

inline Mesen2CoreBase* mesen2_create_core(const RpHost* host, const Mesen2SystemInfo& info, const char* log_name) {
    Mesen2Log log = Mesen2Log::from_host(host);
    log.write(RP_LOG_INFO, "Creating Mesen2 %s core", log_name);

    Mesen2CoreBase* core = new (std::nothrow) Mesen2CoreBase();
    if (!core) {
        log.write(RP_LOG_ERROR, "Mesen2 %s core allocation failed", log_name);
        return nullptr;
    }
    core->log = log;
    core->cpu_type = info.cpu_type;
    core->video_spec = mesen2_default_video_spec(info);

    try {
        mesen2_set_home_folder();

        core->emulator = std::make_unique<Emulator>();
        core->emulator->Initialize(false);

        core->audioDevice = std::make_unique<Mesen2AudioCaptureDevice>();
        core->emulator->GetSoundMixer()->RegisterAudioDevice(core->audioDevice.get());

        core->renderer = std::make_unique<Mesen2FrameCaptureRenderer>(core->emulator.get(), info.default_width,
                                                                      info.default_height);

        EmuSettings* settings = core->emulator->GetSettings();
        mesen2_configure_audio_and_ports(settings);
        if (info.cpu_type == CpuType::Gba) {
            mesen2_configure_gba_bios(settings, log);
        }

        log.write(RP_LOG_INFO, "Mesen2 %s core created", log_name);
    } catch (const std::exception& e) {
        log.write(RP_LOG_ERROR, "Mesen2 %s core creation failed: %s", log_name, e.what());
        mesen2_destroy_core(core, log_name);
        return nullptr;
    }

    return core;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

inline bool mesen2_mount_media(Mesen2CoreBase* core, RpStrView path) {
    if (!core) {
        return false;
    }
    if (!path.ptr || path.len == 0) {
        core->log.write(RP_LOG_ERROR, "Empty ROM path");
        return false;
    }

    std::string rom_path(path.ptr, (size_t)path.len);
    core->log.write(RP_LOG_INFO, "Loading ROM: %s", rom_path.c_str());

    try {
        VirtualFile romFile(rom_path);
        VirtualFile patchFile;
        if (!core->emulator->LoadRom(romFile, patchFile)) {
            core->log.write(RP_LOG_ERROR, "Failed to load ROM");
            return false;
        }

        core->state = RP_CORE_STATE_RUNNING;
        core->rom_path = std::move(rom_path);

        ConsoleType consoleType = core->emulator->GetConsoleType();
        core->inputProvider = std::make_unique<Mesen2InputProvider>(core->emulator.get(), consoleType);

        TimingInfo timing = core->emulator->GetTimingInfo(core->cpu_type);
        core->video_spec.fps = (float)timing.Fps;

        core->log.write(RP_LOG_INFO, "ROM loaded: FPS=%.2f, type=%d", timing.Fps, (int)consoleType);
        return true;
    } catch (const std::exception& e) {
        core->log.write(RP_LOG_ERROR, "Failed to load ROM: %s", e.what());
        return false;
    }
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

inline void mesen2_unmount_media(Mesen2CoreBase* core) {
    if (!core) {
        return;
    }

    core->inputProvider.reset();
    core->emulator->Stop(false);
    core->state = RP_CORE_STATE_IDLE;
    core->rom_path.clear();
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

inline void mesen2_capture_video(Mesen2CoreBase* core, RpCoreFrameContext* ctx) {
    ctx->video_buffer = core->renderer->SwapAndGetFrameBuffer();
    uint32_t w = core->renderer->GetFrameWidth();
    uint32_t h = core->renderer->GetFrameHeight();
    ctx->video_width = w;
    ctx->video_height = h;
    ctx->video_pitch = w * (uint32_t)sizeof(uint32_t);

    if (w != core->video_spec.width || h != core->video_spec.height) {
        core->video_spec.width = w;
        core->video_spec.height = h;
        core->video_spec.visible_x = 0;
        core->video_spec.visible_y = 0;
        core->video_spec.visible_width = w;
        core->video_spec.visible_height = h;
    }
}

inline void mesen2_capture_audio(Mesen2CoreBase* core, RpCoreFrameContext* ctx) {
    core->audioDevice->SwapBuffers();
    ctx->audio_buffer = core->audioDevice->GetAudioBuffer();
    ctx->audio_frames = core->audioDevice->GetAudioFrameCount();
}

inline void mesen2_run_frame(Mesen2CoreBase* core, RpCoreFrameContext* ctx) {
    if (!core || !ctx) {
        return;
    }
    if (core->state != RP_CORE_STATE_RUNNING) {
        return;
    }
    if (core->inputProvider && ctx->input) {
        core->inputProvider->SetInputState(ctx->input);
    }
    mesen2_capture_video(core, ctx);
    mesen2_capture_audio(core, ctx);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

inline void mesen2_reset(Mesen2CoreBase* core) {
    if (!core) {
        return;
    }
    core->log.write(RP_LOG_INFO, "Soft reset");
    core->emulator->Reset();
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

inline void mesen2_hard_reset(Mesen2CoreBase* core) {
    if (!core) {
        return;
    }
    core->log.write(RP_LOG_INFO, "Hard reset (power cycle)");
    // PowerCycle() replaces Mesen2's IConsole and its BaseControlManager, dropping registered input providers.
    core->inputProvider.reset();
    core->emulator->PowerCycle();
    if (core->state == RP_CORE_STATE_RUNNING && core->emulator->GetConsole()) {
        ConsoleType consoleType = core->emulator->GetConsoleType();
        core->inputProvider = std::make_unique<Mesen2InputProvider>(core->emulator.get(), consoleType);
    }
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

inline void mesen2_get_video_spec(Mesen2CoreBase* core, RpCoreVideoSpec* spec) {
    if (core && spec) {
        *spec = core->video_spec;
    }
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

inline void mesen2_get_audio_spec(RpCoreAudioSpec* spec) {
    if (spec) {
        spec->sample_rate = 48000;
        spec->channels = 2;
    }
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

inline uint32_t mesen2_get_state(Mesen2CoreBase* core) {
    return core ? (uint32_t)core->state : (uint32_t)RP_CORE_STATE_IDLE;
}
