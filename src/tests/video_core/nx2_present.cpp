// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/hle/service/nx2_present.h"

namespace {

struct PresentWaitTrace {
    std::vector<std::string> calls;
    bool previous_ready = true;
    bool gpu_waits = false;
};

std::vector<std::string> RunPresentWait(Service::Nx2PresentWait policy, bool previous_ready,
                                        bool gpu_waits) {
    PresentWaitTrace trace{{}, previous_ready, gpu_waits};
    const auto name = [](Service::Nx2Fence fence) {
        return fence.id == 1 ? std::string{"this"} : std::string{"previous"};
    };
    Service::WaitForNx2Present(
        policy, {1, 10}, {2, 9},
        [&](Service::Nx2Fence fence, bool unless_gpu_waits) {
            trace.calls.push_back(name(fence) + (unless_gpu_waits ? "?" : ""));
            return !(unless_gpu_waits && trace.gpu_waits);
        },
        [&](Service::Nx2Fence fence) {
            REQUIRE(fence.id == 2);
            return trace.previous_ready;
        });
    return trace.calls;
}

} // namespace

TEST_CASE("Nx2 present wait runs the listed titles a frame ahead", "[nx2_video]") {
    using Service::Nx2PresentWait;
    CHECK(Service::ChooseNx2PresentWait(nullptr, Settings::MarioKartWorldProgramId) ==
          Nx2PresentWait::PreviousFrameOnly);
    CHECK(Service::ChooseNx2PresentWait(nullptr, Settings::HyruleWarriorsProgramId) ==
          Nx2PresentWait::PreviousFrameOnly);
    CHECK(Service::ChooseNx2PresentWait(nullptr, Service::XenobladeDeSwitch2ProgramId) ==
          Nx2PresentWait::PreviousFrameOnly);
    CHECK(Service::ChooseNx2PresentWait(nullptr, Service::Xenoblade2Switch2ProgramId) ==
          Nx2PresentWait::PreviousFrame);
    CHECK(Service::ChooseNx2PresentWait(nullptr, Service::OcarinaOfTimeSwitch2ProgramId) ==
          Nx2PresentWait::PreviousFrame);
    CHECK(Service::ChooseNx2PresentWait(nullptr, Service::DonkeyKongBananzaSwitch2ProgramId) ==
          Nx2PresentWait::ThisFrame);
    CHECK(Service::ChooseNx2PresentWait(nullptr, Settings::SplatoonRaidersProgramId) ==
          Nx2PresentWait::ThisFrame);
    CHECK(Service::ChooseNx2PresentWait(nullptr, 0x0100FF500E34A000ULL) ==
          Nx2PresentWait::ThisFrameUnlessGpuWaits);
}

TEST_CASE("Nx2 present wait lets EDEN_NX2_FRAMES_AHEAD override the title", "[nx2_video]") {
    using Service::Nx2PresentWait;
    CHECK(Service::ChooseNx2PresentWait("1", Service::DonkeyKongBananzaSwitch2ProgramId) ==
          Nx2PresentWait::PreviousFrame);
    CHECK(Service::ChooseNx2PresentWait("1", Settings::MarioKartWorldProgramId) ==
          Nx2PresentWait::PreviousFrame);
    CHECK(Service::ChooseNx2PresentWait("0", Settings::HyruleWarriorsProgramId) ==
          Nx2PresentWait::ThisFrame);
    CHECK(Service::ChooseNx2PresentWait("", Service::Xenoblade2Switch2ProgramId) ==
          Nx2PresentWait::ThisFrame);
}

TEST_CASE("Nx2 present wait orders the fence waits per policy", "[nx2_video]") {
    using Service::Nx2PresentWait;
    using Calls = std::vector<std::string>;
    CHECK(RunPresentWait(Nx2PresentWait::ThisFrame, false, true) == Calls{"this"});
    CHECK(RunPresentWait(Nx2PresentWait::PreviousFrameOnly, false, true) == Calls{"previous"});
    CHECK(RunPresentWait(Nx2PresentWait::PreviousFrame, true, false) == Calls{"previous"});
    CHECK(RunPresentWait(Nx2PresentWait::PreviousFrame, false, false) ==
          Calls{"previous", "this"});
    CHECK(RunPresentWait(Nx2PresentWait::ThisFrameUnlessGpuWaits, false, false) ==
          Calls{"this?"});
    CHECK(RunPresentWait(Nx2PresentWait::ThisFrameUnlessGpuWaits, true, true) ==
          Calls{"this?", "previous"});
}
