// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "common/common_types.h"
#include "common/game_presets.h"

namespace Service {

inline constexpr u64 DonkeyKongBananzaSwitch2ProgramId = 0x040074A01BF12000ULL;
inline constexpr u64 OcarinaOfTimeSwitch2ProgramId = 0x0400486024DEC000ULL;
inline constexpr u64 XenobladeDeSwitch2ProgramId = 0x0400FF500E34A001ULL;
inline constexpr u64 Xenoblade2Switch2ProgramId = 0x0400E95004038001ULL;

enum class Nx2PresentWait { ThisFrameUnlessGpuWaits, ThisFrame, PreviousFrame, PreviousFrameOnly };

struct Nx2Fence {
    u32 id;
    u32 value;
};

inline Nx2PresentWait ChooseNx2PresentWait(const char* frames_ahead, u64 program_id) {
    if (frames_ahead != nullptr) {
        return frames_ahead[0] == '1' ? Nx2PresentWait::PreviousFrame : Nx2PresentWait::ThisFrame;
    }
    switch (program_id) {
    case DonkeyKongBananzaSwitch2ProgramId:
    case Settings::SplatoonRaidersProgramId:
        return Nx2PresentWait::ThisFrame;
    case Settings::MarioKartWorldProgramId:
    case Settings::HyruleWarriorsProgramId:
    case XenobladeDeSwitch2ProgramId:
        return Nx2PresentWait::PreviousFrameOnly;
    case OcarinaOfTimeSwitch2ProgramId:
    case Xenoblade2Switch2ProgramId:
        return Nx2PresentWait::PreviousFrame;
    default:
        return Nx2PresentWait::ThisFrameUnlessGpuWaits;
    }
}

template <typename Wait, typename IsReady>
void WaitForNx2Present(Nx2PresentWait policy, Nx2Fence current, Nx2Fence previous, Wait&& wait,
                       IsReady&& is_ready) {
    switch (policy) {
    case Nx2PresentWait::ThisFrame:
        wait(current, false);
        return;
    case Nx2PresentWait::PreviousFrameOnly:
        wait(previous, false);
        return;
    case Nx2PresentWait::PreviousFrame: {
        const bool gpu_behind = !is_ready(previous);
        wait(previous, false);
        if (gpu_behind) {
            wait(current, false);
        }
        return;
    }
    case Nx2PresentWait::ThisFrameUnlessGpuWaits:
        if (!wait(current, true)) {
            wait(previous, false);
        }
        return;
    }
}

} // namespace Service
