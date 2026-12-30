// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <optional>
#include "common/common_types.h"
#include "network/room.h"

namespace Core {

class System;
struct LaunchParams {
    std::string argv0{};
    std::string filepath{};
    std::string nickname{};
    std::string password{};
    std::string address{};
    std::string input_profile{};
    std::string program_args{};
    std::optional<std::string> config_path{};
    std::optional<int> selected_user{};
    std::optional<u16> override_gdb_port{};
    std::optional<std::string> log_filter{};
    // --pack-nup <dump> [<out.nup>]: packs a loose dump instead of booting a game (phoenixemu-cli).
    std::optional<std::string> pack_nup_source{};
    // --unpack-nup <file.nup> [<out_dir>]: extracts a NUP back into a loose dump.
    std::optional<std::string> unpack_nup_source{};
    // --edit-nup <file.nup>: rewrites default-language metadata in place.
    std::optional<std::string> edit_nup_source{};
    std::optional<std::string> edit_nup_name{};
    std::optional<std::string> edit_nup_icon{};
    std::optional<std::string> edit_nup_version{};
    std::optional<std::string> edit_nup_publisher{};
    u16 port = Network::DefaultRoomPort;
    bool use_multiplayer = false;
    bool fullscreen = false;
    // --steam (or a game started by Steam, which sets SteamGameId): the game fullscreen at once,
    // no close question, and PhoenixEmu quits when the game stops, so a Steam library entry
    // behaves like the game itself.
    bool from_steam = false;
    bool force_null_render = false;
    bool force_single_core = false;
    // print
    bool print_version = false;
    bool print_help = false;
    // qt
    bool launch_hlaunch = false;
    bool launch_qlaunch = false;
    bool launch_setup = false;
};

LaunchParams ParseLaunchParams(Core::System& system, int argc, char *argv[], wchar_t *argv_w[],
                               int argc_w = -1) noexcept;
/// Without a system: -u names are not looked up.
LaunchParams ParseLaunchParams(int argc, char *argv[]) noexcept;
LaunchParams ParseLaunchParams(int argc, char *argv[], wchar_t *argv_w[],
                               int argc_w = -1) noexcept;
/// What -h/--help and -v/--version print, or nothing when neither is given.
std::optional<std::string> LaunchInformationText(int argc, char *argv[]);
void ApplyLaunchParams(LaunchParams const& lp) noexcept;

}
