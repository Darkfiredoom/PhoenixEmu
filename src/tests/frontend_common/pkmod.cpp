// SPDX-FileCopyrightText: 2026 PhoenixEmu contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <filesystem>
#include <fstream>

#include <catch2/catch_test_macros.hpp>

#include "frontend_common/pkmod.h"

namespace {

struct TempDir {
    std::filesystem::path path;
    explicit TempDir(const char* name)
        : path{std::filesystem::temp_directory_path() / name} {
        std::filesystem::remove_all(path);
        std::filesystem::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

} // Anonymous namespace

TEST_CASE("pkmod: manifest values are trimmed and unquoted", "[frontend][pkmod]") {
    TempDir dir{"phoenix-pkmod-manifest"};
    const auto manifest_path = dir.path / "mod.toml";
    std::ofstream{manifest_path} <<
        "# comment\n"
        "id = \"discord-status\"\n"
        "name =   \"Discord Status\"   \n"
        "version = 1.2.3\n"
        "description = \"\"\n"
        "authors = [\"alice\", \"bob\"]\n"
        "game = [\"0400000000000000\", \"0400000000000001\"]\n"
        "\n"
        "[[settings]]\n"
        "key = \"show_avatar\"\n"
        "type = \"bool\"\n"
        "default = \"true\"\n"
        "label = \"Show avatar\"\n"
        "restart = \"true\"\n";

    const auto manifest = PkMod::ParseManifest(manifest_path);
    REQUIRE(manifest.has_value());
    CHECK(manifest->id == "discord-status");
    CHECK(manifest->name == "Discord Status");
    CHECK(manifest->version == "1.2.3");
    CHECK(manifest->description.empty());
    REQUIRE(manifest->authors.size() == 2);
    CHECK(manifest->authors[0] == "alice");
    CHECK(manifest->authors[1] == "bob");
    REQUIRE(manifest->game_versions.size() == 2);
    CHECK(manifest->game_versions[0] == "0400000000000000");
    CHECK(manifest->game_versions[1] == "0400000000000001");
    REQUIRE(manifest->settings.size() == 1);
    CHECK(manifest->settings[0].key == "show_avatar");
    CHECK(manifest->settings[0].type == "bool");
    CHECK(manifest->settings[0].default_value == "true");
    CHECK(manifest->settings[0].label == "Show avatar");
    CHECK(manifest->settings[0].restart);
}

TEST_CASE("pkmod: a manifest without an id is rejected", "[frontend][pkmod]") {
    TempDir dir{"phoenix-pkmod-no-id"};
    const auto manifest_path = dir.path / "mod.toml";
    std::ofstream{manifest_path} << "name = \"No Id\"\n";
    CHECK_FALSE(PkMod::ParseManifest(manifest_path).has_value());
    CHECK_FALSE(PkMod::ParseManifest(dir.path / "missing.toml").has_value());
}
