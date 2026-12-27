// SPDX-FileCopyrightText: Copyright 2026 PhoenixEmu contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/hle/service/nvdrv/devices/nx2_stub_device.h"

TEST_CASE("A closed session's address space hears of no more Switch 2 mappings",
          "[core][nvdrv][nx2_closed_session]") {
    using Service::Nvidia::Devices::Nx2GpuMemoryRegistry;
    Nx2GpuMemoryRegistry registry;

    std::vector<std::pair<u64, u64>> applet_mappings;
    std::vector<std::pair<u64, u64>> other_mappings;
    const auto listener = [](std::vector<std::pair<u64, u64>>* out) {
        return [out](u64 gpu_address, u64 cpu_address, u64 size) {
            out->emplace_back(gpu_address, size);
        };
    };
    const auto noop = [](u64, u64) {};
    const auto noop_release = [](u64, u64) {};
    const auto noop_sparse = [](u64, u64, bool) {};
    const auto noop_back = [](u64, u64, u64) {};
    const auto noop_tile = [](u64, u64, u64) {};

    constexpr size_t applet_asid = 1;
    constexpr size_t other_asid = 2;
    registry.AddListener(&applet_mappings, listener(&applet_mappings), noop, noop_release,
                         noop_sparse, noop_back, noop_tile, applet_asid);
    registry.AddListener(&other_mappings, listener(&other_mappings), noop, noop_release,
                         noop_sparse, noop_back, noop_tile, other_asid);

    // The applet exits without closing its address space; its ASID can be reused.
    registry.CloseProcess(applet_asid);

    registry.Register(0x10000, 0x4000);
    REQUIRE(applet_mappings.empty());
    REQUIRE(other_mappings == std::vector<std::pair<u64, u64>>{{0x10000, 0x4000}});

    // The closed process's shared device ranges are dropped too.
    u64 next_device = 0x100000;
    const auto allocate = [&next_device] {
        const u64 device_address = next_device;
        next_device += 0x20000;
        return device_address;
    };
    REQUIRE(registry.AcquireDeviceRange(applet_asid, 0x20000, 0x4000, allocate) == 0x100000);
    REQUIRE(registry.AcquireDeviceRange(other_asid, 0x20000, 0x4000, allocate) == 0x120000);
    registry.CloseProcess(applet_asid);
    REQUIRE(registry.AcquireDeviceRange(applet_asid, 0x20000, 0x4000, allocate) == 0x140000);
    REQUIRE(registry.AcquireDeviceRange(other_asid, 0x20000, 0x4000, allocate) == 0x120000);
}
