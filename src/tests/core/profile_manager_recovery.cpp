// SPDX-FileCopyrightText: Copyright 2026 PhoenixEmu contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <chrono>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "common/fs/path_util.h"
#include "common/settings.h"
#include "common/uuid.h"
#include "core/hle/service/acc/profile_manager.h"

namespace {

using Service::Account::ProfileManager;

struct NandFixture {
    NandFixture() {
        std::mt19937_64 rng{std::random_device{}()};
        do {
            nand = std::filesystem::temp_directory_path() /
                   ("phoenix-profile-recovery-" + std::to_string(rng()));
        } while (!std::filesystem::create_directory(nand));
        Common::FS::SetEdenPath(Common::FS::EdenPath::NANDDir, nand);
        Common::FS::SetEdenPath(Common::FS::EdenPath::SaveDir, nand);
    }
    ~NandFixture() {
        Common::FS::SetEdenPath(Common::FS::EdenPath::NANDDir, previous_nand);
        Common::FS::SetEdenPath(Common::FS::EdenPath::SaveDir, previous_saves);
        Settings::values.current_user = previous_user;
        std::error_code error;
        std::filesystem::remove_all(nand, error);
    }

    const std::filesystem::path previous_nand = Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir);
    const std::filesystem::path previous_saves = Common::FS::GetEdenPath(Common::FS::EdenPath::SaveDir);
    const s32 previous_user = Settings::values.current_user.GetValue();
    std::filesystem::path nand;
};

} // namespace

// FindOrphanedProfiles took every folder under save/0000000000000000 for a user ID, so a title
// folder copied in by hand showed the orphaned-profile dialog at every start, and an empty one was
// deleted. Detection now reports only 32-hex user IDs with save data and leaves all folders alone.
TEST_CASE("Only user ID folders count as orphaned profiles", "[core][acc]") {
    NandFixture fixture;
    Settings::values.current_user = 0;
    ProfileManager manager;
    const auto saves = fixture.nand / "user/save/0000000000000000";
    const auto title = saves / "0400486024DEC000";
    const auto other = saves / "foo";
    const auto orphan = std::string{"11111111111111111111111111111111"};
    const auto empty_orphan = std::string{"2222222222222222222222222222222a"};
    for (const auto& dir : {title / "sub", other / "sub", saves / orphan / "0100000000010000",
                            saves / empty_orphan / "0100000000010000"}) {
        REQUIRE(std::filesystem::create_directories(dir));
    }
    std::ofstream{saves / orphan / "0100000000010000/save.bin"} << "save";
    std::ofstream{saves / orphan / "0100000000010000/.yuzu_save_size"} << "metadata";
    std::ofstream{saves / empty_orphan / "0100000000010000/.yuzu_save_size"} << "metadata";
    std::ofstream{title / "save.bin"} << "save";

    const auto orphaned = manager.FindOrphanedProfiles();
    CHECK(orphaned == std::vector{orphan});
    CHECK(std::filesystem::exists(title / "save.bin"));
    CHECK(std::filesystem::exists(other / "sub"));
    CHECK(std::filesystem::exists(saves / orphan / "0100000000010000/save.bin"));
    CHECK(std::filesystem::exists(saves / empty_orphan / "0100000000010000/.yuzu_save_size"));

    // Empty title and other folders are not removed either.
    std::filesystem::remove(title / "save.bin");
    CHECK(manager.FindOrphanedProfiles() == std::vector{orphan});
    CHECK(std::filesystem::exists(title / "sub"));
    CHECK(std::filesystem::exists(other / "sub"));
}

TEST_CASE("Recovery registers a user for saves outside the configured NAND", "[core][acc]") {
    NandFixture fixture;
    Settings::values.current_user = 0;
    ProfileManager manager;
    const auto current = manager.GetUser(0);
    const Common::UUID orphan{"1a02030405060708090a0b0c0d0e0f10"};
    const std::string folder{"100F0E0D0C0B0A09080706050403021A"};
    const auto saves = fixture.nand / "custom-saves";
    const auto title = saves / "user/save/0000000000000000" / folder / "01007EF00011E000";
    REQUIRE(std::filesystem::create_directories(title));
    std::ofstream{title / "save.bin"} << "original game progress";
    const auto wrong_location = fixture.nand / "user/save/0000000000000000" /
                                "11111111111111111111111111111111" / "01007EF00011E000";
    REQUIRE(std::filesystem::create_directories(wrong_location));
    std::ofstream{wrong_location / "save.bin"} << "not in the game's save directory";
    Common::FS::SetEdenPath(Common::FS::EdenPath::SaveDir, saves);

    REQUIRE(manager.FindOrphanedProfiles() == std::vector{folder});
    REQUIRE(manager.RestoreUser(orphan, "Recovered saves"));
    CHECK(manager.GetUser(0) == current);
    CHECK(manager.GetUser(1) == orphan);
    CHECK(manager.FindOrphanedProfiles().empty());

    ProfileManager restarted;
    CHECK(restarted.GetUser(0) == current);
    CHECK(restarted.GetUser(1) == orphan);
    CHECK(restarted.FindOrphanedProfiles().empty());
    std::string saved;
    std::getline(std::ifstream{title / "save.bin"}, saved);
    CHECK(saved == "original game progress");
}

TEST_CASE("Recovery will not replace a changed user table", "[core][acc]") {
    NandFixture fixture;
    Settings::values.current_user = 0;
    ProfileManager manager;
    ProfileManager other;
    const auto other_user = Common::UUID::MakeRandom();
    REQUIRE(other.CreateNewUser(other_user, "Other user").IsSuccess());
    other.WriteUserSaveFile();

    const auto orphan = Common::UUID::MakeRandom();
    CHECK_FALSE(manager.RestoreUser(orphan, "Recovered saves"));
    CHECK(manager.GetUserCount() == 1);
    ProfileManager restarted;
    CHECK(restarted.GetUser(1) == other_user);
    CHECK_FALSE(restarted.UserExists(orphan));
}
