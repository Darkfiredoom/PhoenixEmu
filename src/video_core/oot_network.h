// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <mutex>

#include "common/common_types.h"
#include "common/settings.h"
#include "video_core/engines/maxwell_3d.h"

// The Legend of Zelda: Ocarina of Time's anti-aliasing. After tonemapping, the game runs a
// single-frame tensor network on the tonemapped image and an output pass that sharpens the result
// hard. The No sharpening setting replaces the output pass with a copy of the tonemapped image
// and can also skip the update's network passes (docs/nx2/oot-network-bypass.md).
//
// The update and the base game use different native output programs.
namespace VideoCommon::OotNetwork {

constexpr u64 ProgramId = 0x0400486024DEC000ULL;

// Native program keys of the network's compute passes.
constexpr u64 PrepassProgramKey = 0x8475d671e6967428ULL;
constexpr u64 NetworkProgramKey = 0x42593194bb0b2b32ULL;
constexpr u64 OutputProgramKey = 0xda6df3e54c716df2ULL;
// Ocarina of Time Switch 2 (2.0.1): same prepass/network programs, another output pass program.
constexpr u64 OutputProgramKeySwitch2 = 0x6f9367bd41dc0b58ULL;

// Base v65536 output passes sample cb0+0xc0 and store to cb0+0xd0. Match them
// before translation because the translator may reject their per-tap gathers.
struct BaseOutputProgram {
    u32 first_word;
    u32 size;
    u64 key;
};

constexpr std::array BaseOutputPrograms{
    BaseOutputProgram{0x006b7919, 0x57a0, 0x1e49acb491d9fb59ULL},
    BaseOutputProgram{0x00397919, 0x6430, 0x2142429c43740683ULL},
    BaseOutputProgram{0x003c7919, 0x6690, 0xd01939a775921a6cULL},
    BaseOutputProgram{0x00017919, 0x6430, 0x33c278200d771cd9ULL},
    BaseOutputProgram{0x003c7919, 0x66f0, 0x83deec1743ddee73ULL},
    BaseOutputProgram{0x00017919, 0x6250, 0x58bdd5733e364169ULL},
};

/// Constant buffer 0 offset of the output pass's texture handle for the image it samples. On the
/// update this is the HDR scene the tonemap pass reads, not the tonemapped image.
constexpr u32 InputImageHandleOffset = 0xc0;

/// Constant buffer 0 offset of the output pass's texture handle for the B10G11R11 image it writes
/// (the scene image the rest of the frame uses).
constexpr u32 OutputImageHandleOffset = 0xd0;

/// Owned by the rasterizer: the tonemap pass draws on the 3D engine, and the network's passes do
/// not all run on the same compute engine.
struct BypassState {
    std::mutex mutex;
    /// Render target 0 of the latest draw IsTonemapCandidate accepted since the last output pass,
    /// under mutex. Valid while latest_address is not 0.
    Tegra::Engines::Maxwell3D::Regs::RenderTargetConfig latest_draw{};
    std::atomic<u64> latest_address{};
    /// The input's size and the output's address at the latest output pass, 0 until one is seen.
    std::atomic<u32> input_width{};
    std::atomic<u32> input_height{};
    std::atomic<u64> output_address{};
    std::atomic<bool> output_replaced{}; ///< the latest output pass was replaced
    /// The prepass was skipped and no output pass has been replaced since.
    std::atomic<bool> output_pending{};
    /// The first native program dispatched after the network, 0 until one is seen.
    std::atomic<u64> after_network{};
};

/// Set when one of the network's passes can't be built on this GPU (handheld PCs on RADV): the
/// output pass would never write the scene, so the picture stays black. No sharpening's copy
/// draws it instead, for the rest of the session.
inline std::atomic<bool> forced_bypass{false};

/// Whether a B10G11R11 draw can hold the image the output pass shows: it has the size of the
/// output pass's input and is not its output. The latest such draw before the output pass is the
/// tonemap, whichever shader draws it, because it comes after the scene draws into the input.
constexpr bool IsTonemapCandidate(u64 address, u32 width, u32 height, u32 input_width,
                                  u32 input_height, u64 output_address) {
    return address != 0 && address != output_address && input_width != 0 && input_height != 0 &&
           width == input_width && height == input_height;
}

inline bool BypassEnabled(u64 program_id) {
    return program_id == ProgramId &&
           (Settings::values.oot_anti_aliasing.GetValue() ==
                Settings::OotAntiAliasing::NoSharpening ||
            forced_bypass.load(std::memory_order_relaxed));
}

constexpr bool IsNetworkPass(u64 native_key) {
    return native_key == PrepassProgramKey || native_key == NetworkProgramKey ||
           native_key == OutputProgramKey || native_key == OutputProgramKeySwitch2;
}

} // namespace VideoCommon::OotNetwork
