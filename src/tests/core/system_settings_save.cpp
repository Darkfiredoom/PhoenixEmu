// SPDX-FileCopyrightText: Copyright 2026 PhoenixEmu contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <filesystem>
#include <memory>

#include <catch2/catch_test_macros.hpp>

#include "common/fs/path_util.h"
#include "core/core.h"
#include "core/hle/service/cmif_types.h"
#include "core/hle/service/psc/time/common.h"
#include "core/hle/service/set/system_settings_server.h"
#include "tests/core/system_test_context.h"

TEST_CASE("System settings survive a save that cannot replace their file",
          "[core][system_settings]") {
    using namespace Service::PSC::Time;
    using namespace Service::Set;

    ScopedSystemTestContext environment;
    Core::System system;
    const auto record = Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) /
                        "system/save/8000000000000050/settings.dat";
    const LocationName blocked_zone{"America/Los_Angeles"};
    const LocationName saved_zone{"Europe/Amsterdam"};
    const LocationName default_zone{"UTC"};
    LocationName zone{};

    {
        auto settings = std::make_shared<ISystemSettingsServer>(system);
        REQUIRE(settings->GetDeviceTimeZoneLocationName(&zone).IsSuccess());
        REQUIRE(zone == default_zone);

        // No file replaces a folder that has something in it, on any system.
        REQUIRE(std::filesystem::remove(record));
        REQUIRE(std::filesystem::create_directories(record / "in_use"));
        CHECK(settings->SetDeviceTimeZoneLocationName(blocked_zone).IsSuccess());
        REQUIRE(settings->GetDeviceTimeZoneLocationName(&zone).IsSuccess());
        CHECK(zone == blocked_zone);
        REQUIRE(std::filesystem::remove_all(record) == 2);

        CHECK(settings->SetDeviceTimeZoneLocationName(saved_zone).IsSuccess());
        CHECK(std::filesystem::is_regular_file(record));
    }

    auto reopened = std::make_shared<ISystemSettingsServer>(system);
    REQUIRE(reopened->GetDeviceTimeZoneLocationName(&zone).IsSuccess());
    CHECK(zone == saved_zone);
}
