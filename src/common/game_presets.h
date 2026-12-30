// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "common/settings.h"

namespace Settings {

inline constexpr u64 MarioKartWorldProgramId = 0x0400C3F00006E000ULL;
inline constexpr u64 KirbyAirRidersProgramId = 0x040077201BE50000ULL;
inline constexpr u64 KirbyForgottenLandNx2ProgramId = 0x04004D300C5AE001ULL;
inline constexpr u64 MarioPartyJamboreeNx2ProgramId = 0x0400965017338001ULL;

inline void SetMarioKartWorldRecommendedSettings(Values& settings, bool global) {
    const auto session = [global](auto& setting, auto value) {
        setting.SetGlobal(global);
        setting.SetValue(value);
    };
    session(settings.renderer_backend, RendererBackend::Vulkan);
    session(settings.resolution_setup, ResolutionSetup::Res1X);
    session(settings.gpu_accuracy, GpuAccuracy::Low);
    session(settings.use_asynchronous_shaders, true);
    session(settings.astc_recompression, AstcRecompression::Bc3);
    session(settings.vram_usage_mode, VramUsageMode::Auto);
    session(settings.use_reactive_flushing, false);
    session(settings.vsync_mode, VSyncMode::FifoRelaxed);
    session(settings.use_docked_mode, ConsoleMode::Handheld);
    session(settings.scaling_filter, ScalingFilter::ScaleForce);
    session(settings.anti_aliasing, AntiAliasing::Fxaa);
}

inline bool ApplyMarioKartWorldPreset(Values& settings, u64 program_id, bool accepted) {
    if (!accepted || program_id != MarioKartWorldProgramId) {
        return false;
    }
    SetMarioKartWorldRecommendedSettings(settings, false);
    return true;
}

// --- Pokopia (RE Engine, Switch 2) ---
inline constexpr u64 PokokpiaProgramId = 0x0400A3A01EE4C000ULL;

inline void SetPokopiaRecommendedSettings(Values& settings, bool global) {
    const auto session = [global](auto& setting, auto value) {
        setting.SetGlobal(global);
        setting.SetValue(value);
    };
    session(settings.renderer_backend, RendererBackend::Vulkan);
    session(settings.resolution_setup, ResolutionSetup::Res1X);
    session(settings.gpu_accuracy, GpuAccuracy::Low);
    session(settings.use_asynchronous_shaders, true);
    session(settings.preload_shaders_on_boot, true);
    session(settings.astc_recompression, AstcRecompression::Bc3);
    session(settings.vram_usage_mode, VramUsageMode::Auto);
    session(settings.use_reactive_flushing, true);
    session(settings.native_async_draws, NativeAsyncDraws::Transient);
    session(settings.native_pipeline_wait_ms, u32{4});
    session(settings.use_disk_shader_cache, true);
    session(settings.gpu_clock, GpuClock::Boost);
    session(settings.pin_gpu_threads, true);
    session(settings.frame_pacing_mode, FramePacingMode::Target_Auto);
}

inline bool ApplyPokopiaPreset(Values& settings, u64 program_id, bool accepted) {
    if (!accepted || program_id != PokokpiaProgramId) {
        return false;
    }
    SetPokopiaRecommendedSettings(settings, false);
    return true;
}

// --- Hyrule Warriors: Age of Imprisonment (Switch 2) ---
// Handheld (default) stays near 1120x630 vs 1600x900 docked, while res scaling misses main
// targets; FXAA helps since the title lacks its own AA.
inline constexpr u64 HyruleWarriorsProgramId = 0x04003F40232DE000ULL;

inline void SetHyruleWarriorsRecommendedSettings(Values& settings, bool global) {
    const auto session = [global](auto& setting, auto value) {
        setting.SetGlobal(global);
        setting.SetValue(value);
    };
    session(settings.renderer_backend, RendererBackend::Vulkan);
    session(settings.resolution_setup, ResolutionSetup::Res1X);
    session(settings.gpu_accuracy, GpuAccuracy::Low);
    session(settings.use_asynchronous_shaders, true);
    session(settings.astc_recompression, AstcRecompression::Bc3);
    session(settings.vram_usage_mode, VramUsageMode::Auto);
    session(settings.use_docked_mode, ConsoleMode::Docked);
    session(settings.scaling_filter, ScalingFilter::ScaleForce);
    session(settings.anti_aliasing, AntiAliasing::Fxaa);
}

inline bool ApplyHyruleWarriorsPreset(Values& settings, u64 program_id, bool accepted) {
    if (!accepted || program_id != HyruleWarriorsProgramId) {
        return false;
    }
    SetHyruleWarriorsRecommendedSettings(settings, false);
    return true;
}

// --- Yoshi and the Mysterious Book (Switch 2) ---
// Docked raises internal render res from 640x360 to 960x540 before the game's upscaler; its
// output is already anti-aliased so FXAA only softens it.
inline constexpr u64 YoshiProgramId = 0x0400245021D2C000ULL;

inline void SetYoshiRecommendedSettings(Values& settings, bool global) {
    const auto session = [global](auto& setting, auto value) {
        setting.SetGlobal(global);
        setting.SetValue(value);
    };
    session(settings.renderer_backend, RendererBackend::Vulkan);
    session(settings.resolution_setup, ResolutionSetup::Res1X);
    session(settings.gpu_accuracy, GpuAccuracy::Low);
    session(settings.use_asynchronous_shaders, true);
    session(settings.astc_recompression, AstcRecompression::Bc3);
    session(settings.vram_usage_mode, VramUsageMode::Auto);
    session(settings.use_reactive_flushing, true);
    session(settings.use_docked_mode, ConsoleMode::Docked);
    session(settings.scaling_filter, ScalingFilter::ScaleForce);
    session(settings.anti_aliasing, AntiAliasing::None);
}

inline bool ApplyYoshiPreset(Values& settings, u64 program_id, bool accepted) {
    if (!accepted || program_id != YoshiProgramId) {
        return false;
    }
    SetYoshiRecommendedSettings(settings, false);
    return true;
}

// --- Splatoon Raiders (Switch 2) ---
inline constexpr u64 SplatoonRaidersProgramId = 0x0400380020056000ULL;

inline void SetSplatoonRaidersRecommendedSettings(Values& settings, bool global) {
    const auto session = [global](auto& setting, auto value) {
        setting.SetGlobal(global);
        setting.SetValue(value);
    };
    session(settings.vsync_mode, VSyncMode::Mailbox);
}

inline bool ApplySplatoonRaidersPreset(Values& settings, u64 program_id, bool accepted) {
    if (!accepted || program_id != SplatoonRaidersProgramId) {
        return false;
    }
    SetSplatoonRaidersRecommendedSettings(settings, false);
    return true;
}

} // namespace Settings
