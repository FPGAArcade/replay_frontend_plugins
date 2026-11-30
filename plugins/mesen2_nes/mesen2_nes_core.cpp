///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// Mesen2 NES Core Plugin - Wrapper around Mesen2 NES emulator
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#include "Core/NES/NesConsole.h"
#include "mesen2_shared.h"

// NES 2C02 PPU palette - "Composite Direct" by FirebrandX.
// Copied to NesConfig.UserPalette before creating the video filter (default is all-zero).
static const uint32_t s_default_nes_palette[64] = {
    0xFF656565, 0xFF00127D, 0xFF18008E, 0xFF360082, 0xFF56005D, 0xFF5A0018, 0xFF4F0500, 0xFF381900,
    0xFF1D3100, 0xFF003D00, 0xFF004100, 0xFF003B17, 0xFF002E55, 0xFF000000, 0xFF000000, 0xFF000000,
    0xFFAFAFAF, 0xFF194EC8, 0xFF472FE3, 0xFF6B1FD7, 0xFF931BAE, 0xFF9E1A5E, 0xFF993200, 0xFF7B4B00,
    0xFF5B6700, 0xFF267A00, 0xFF008200, 0xFF007A3E, 0xFF006E8A, 0xFF000000, 0xFF000000, 0xFF000000,
    0xFFFFFFFF, 0xFF64A9FF, 0xFF8E89FF, 0xFFB676FF, 0xFFE06FFF, 0xFFEF6CC4, 0xFFF0806A, 0xFFD8982C,
    0xFFB9B40A, 0xFF83CB0C, 0xFF5BD63F, 0xFF4AD17E, 0xFF4DC7CB, 0xFF4C4C4C, 0xFF000000, 0xFF000000,
    0xFFFFFFFF, 0xFFC7E5FF, 0xFFD9D9FF, 0xFFE9D1FF, 0xFFF9CEFF, 0xFFFFCCF1, 0xFFFFD4CB, 0xFFF8DFB1,
    0xFFEDEAA4, 0xFFD6F4A4, 0xFFC5F8B8, 0xFFBEF6D3, 0xFFBFF1F1, 0xFFB9B9B9, 0xFF000000, 0xFF000000,
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
// NES system configuration

static const RpCoreActionLabel s_nes_digital_actions[] = {
    { RP_CORE_DIGITAL_UP, "Up" },         { RP_CORE_DIGITAL_DOWN, "Down" },   { RP_CORE_DIGITAL_LEFT, "Left" },
    { RP_CORE_DIGITAL_RIGHT, "Right" },   { RP_CORE_DIGITAL_ACTION, "A" },    { RP_CORE_DIGITAL_SECONDARY, "B" },
    { RP_CORE_DIGITAL_SELECT, "Select" }, { RP_CORE_DIGITAL_START, "Start" },
};

static const Mesen2SystemInfo s_nes_info = {
    .emu_name = "Mesen2",
    .system_name = "Nintendo Entertainment System",
    .extensions = "nes|fds|unf|unif|nsf|nsfe",
    .requires_bios = false,
    .default_width = 256,
    .default_height = 240,
    .default_fps = 60.0988f,
    .cpu_type = CpuType::Nes,
    .visible_x = 0,
    .visible_y = 8,
    .visible_width = 256,
    .visible_height = 224,
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

static void mesen2_nes_get_info(RpCoreInfo* info) {
    if (!info || info->size < (uint32_t)sizeof(RpCoreInfo)) {
        return;
    }
    info->size = (uint32_t)sizeof(RpCoreInfo);
    info->emu_name = s_nes_info.emu_name;
    info->emu_version = "2.0";
    info->system_name = s_nes_info.system_name;
    info->supported_extensions = s_nes_info.extensions;
    info->digital_actions = s_nes_digital_actions;
    info->digital_action_count = (uint32_t)(sizeof(s_nes_digital_actions) / sizeof(s_nes_digital_actions[0]));
    info->analog_actions = nullptr;
    info->analog_action_count = 0;
    info->requires_bios = s_nes_info.requires_bios;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

static void* mesen2_nes_create(const RpHost* host) {
    Mesen2CoreBase* core = mesen2_create_core(host, s_nes_info, "NES");
    if (!core) {
        return nullptr;
    }

    EmuSettings* settings = core->emulator->GetSettings();
    NesConfig& nesConfig = settings->GetNesConfig();
    memcpy(nesConfig.UserPalette, s_default_nes_palette, sizeof(s_default_nes_palette));

    return core;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

static void mesen2_nes_destroy(void* inst) {
    mesen2_destroy_core((Mesen2CoreBase*)inst, "NES");
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

static bool mesen2_nes_mount_media(void* inst, RpStrView path) {
    return mesen2_mount_media((Mesen2CoreBase*)inst, path);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

static void mesen2_nes_unmount_media(void* inst) {
    mesen2_unmount_media((Mesen2CoreBase*)inst);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

static void mesen2_nes_run_frame(void* inst, RpCoreFrameContext* ctx) {
    mesen2_run_frame((Mesen2CoreBase*)inst, ctx);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

static void mesen2_nes_reset(void* inst) {
    mesen2_reset((Mesen2CoreBase*)inst);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

static void mesen2_nes_hard_reset(void* inst) {
    mesen2_hard_reset((Mesen2CoreBase*)inst);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

static void mesen2_nes_get_video_spec(void* inst, RpCoreVideoSpec* spec) {
    mesen2_get_video_spec((Mesen2CoreBase*)inst, spec);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

static void mesen2_nes_get_audio_spec(void* inst, RpCoreAudioSpec* spec) {
    (void)inst;
    mesen2_get_audio_spec(spec);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

static uint32_t mesen2_nes_get_state(void* inst) {
    return mesen2_get_state((Mesen2CoreBase*)inst);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

// The config word is the DIP switch word: a VS System cartridge's switches, or a mapper's.
static void mesen2_nes_set_config_bitmask(void* inst, uint32_t config_value) {
    Mesen2CoreBase* core = (Mesen2CoreBase*)inst;
    if (core) {
        core->emulator->GetSettings()->GetGameConfig().DipSwitches = config_value;
    }
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

static const RpCoreAPI s_mesen2_nes_api = {
    .size = (uint32_t)sizeof(RpCoreAPI),
    .abi_version = RP_CORE_ABI_VERSION,
    .caps = RP_CORE_CAP_SOFT_RESET | RP_CORE_CAP_HARD_RESET | RP_CORE_CAP_DIP_SWITCHES,
    .reserved = 0,
    .get_info = mesen2_nes_get_info,
    .create = mesen2_nes_create,
    .destroy = mesen2_nes_destroy,
    .mount_media = mesen2_nes_mount_media,
    .run_frame = mesen2_nes_run_frame,
    .get_video_spec = mesen2_nes_get_video_spec,
    .get_audio_spec = mesen2_nes_get_audio_spec,
    .unmount_media = mesen2_nes_unmount_media,
    .reset = mesen2_nes_reset,
    .hard_reset = mesen2_nes_hard_reset,
    .get_state = mesen2_nes_get_state,
    .serialize = nullptr,
    .deserialize = nullptr,
    .set_config_bitmask = mesen2_nes_set_config_bitmask,
    .set_config_int = nullptr,
    .set_config_float = nullptr,
    .set_config_bool = nullptr,
    .set_config_string = nullptr,
    .get_config_string = nullptr,
    .get_media_slots = nullptr,
    .set_media = nullptr,
    .next_side = nullptr,
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

extern "C" RP_CORE_EXPORT const RpCoreAPI* rp_core_plugin_get(uint32_t host_abi_version) {
    if (host_abi_version != RP_CORE_ABI_VERSION) {
        return nullptr;
    }
    return &s_mesen2_nes_api;
}
