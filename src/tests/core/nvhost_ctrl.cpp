// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <chrono>
#include <thread>

#include <catch2/catch_test_macros.hpp>

#include "core/hle/service/nvdrv/devices/nvhost_ctrl.h"
#include "video_core/host1x/syncpoint_manager.h"

TEST_CASE("SyncpointManager::WaitHostFor bounds stalled waits and wakes on increment",
          "[nvhost_ctrl][host_wait_bound]") {
    using Service::Nvidia::Devices::nvhost_ctrl;
    static_assert(nvhost_ctrl::StalledHostWaitBound == std::chrono::milliseconds{500});

    Tegra::Host1x::SyncpointManager syncpoints;

    CHECK(syncpoints.WaitHostFor(0, 0, std::chrono::milliseconds{50}));
    CHECK(syncpoints.WaitHostFor(
        static_cast<u32>(Tegra::Host1x::SyncpointManager::NUM_MAX_SYNCPOINTS), 1,
        std::chrono::milliseconds{50}));

    const auto start = std::chrono::steady_clock::now();
    CHECK_FALSE(syncpoints.WaitHostFor(0, 1, std::chrono::milliseconds{60}));
    CHECK(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds{50});

    std::jthread incrementer{[&](std::stop_token) {
        std::this_thread::sleep_for(std::chrono::milliseconds{15});
        syncpoints.IncrementHost(0);
    }};
    CHECK(syncpoints.WaitHostFor(0, 1, std::chrono::milliseconds{2000}));
}
