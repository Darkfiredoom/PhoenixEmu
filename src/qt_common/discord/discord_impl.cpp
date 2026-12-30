// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2018 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <chrono>
#include <cstdlib>
#include <string>
#include <vector>

#include <boost/algorithm/string/replace.hpp>
#include "common/httplib.h"

#include <discord_rpc.h>
#include <fmt/format.h>

#include "common/common_types.h"
#include "common/logging.h"
#include "common/string_util.h"
#include "core/core.h"
#include "core/loader/loader.h"

#include "discord_impl.h"

#ifdef PHOENIX_BUNDLED_OPENSSL
#include <openssl/cert.h>
#endif

namespace DiscordRPC {

namespace {

/// PhoenixEmu's Discord application (discord.com/developers/applications): its name is what
/// Discord shows as "Playing ...". Empty: presence stays off. PHOENIXEMU_DISCORD_APP_ID=<id>
/// sets it for a test.
constexpr char PhoenixEmuDiscordAppId[] = "1571382069651705936";

std::string AppId() {
    if (const char* const forced = std::getenv("PHOENIXEMU_DISCORD_APP_ID");
        forced != nullptr && forced[0] != '\0') {
        return forced;
    }
    return PhoenixEmuDiscordAppId;
}

constexpr char LogoText[] = "PhoenixEmu";
constexpr char LogoUrl[] =
    "https://raw.githubusercontent.com/Darkfiredoom/PhoenixEmu/main/dist/branding/"
    "phoenixemu_icon.png";

std::string LogoAsset() {
    if (const char* const forced = std::getenv("PHOENIXEMU_DISCORD_ICON");
        forced != nullptr && forced[0] != '\0') {
        return forced;
    }
    return LogoUrl;
}

s64 Now() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

} // Anonymous namespace

DiscordImpl::DiscordImpl(Core::System& system_) : system{system_} {
    const std::string app_id = AppId();
    if (app_id.empty()) {
        LOG_INFO(Frontend, "Discord presence: no PhoenixEmu application ID in this build; off");
        return;
    }
    DiscordEventHandlers handlers{};
    handlers.ready = [](const DiscordUser* user) {
        LOG_INFO(Frontend, "Discord presence connected: {}", user->username);
    };
    handlers.errored = [](int error_code, const char* message) {
        LOG_ERROR(Frontend, "Discord presence error ({}): {}", error_code, message);
    };
    handlers.disconnected = [](int error_code, const char* message) {
        LOG_INFO(Frontend, "Discord presence disconnected ({}): {}", error_code, message);
    };
    Discord_Initialize(app_id.c_str(), &handlers, 1, nullptr);
    initialized = true;
}

DiscordImpl::~DiscordImpl() {
    if (lookup.joinable()) {
        lookup.join();
    }
    if (initialized) {
        Discord_ClearPresence();
        Discord_Shutdown();
    }
}

void DiscordImpl::Pause() {
    if (initialized) {
        Discord_ClearPresence();
    }
}

std::string DiscordImpl::GetGameString(const std::string& title) {
    // Convert to lowercase
    std::string icon_name = Common::ToLower(title);

    // Replace spaces with dashes
    std::replace(icon_name.begin(), icon_name.end(), ' ', '-');
    boost::replace_all(icon_name, "é", "e");

    // Remove non-alphanumeric characters but keep dashes
    std::erase_if(icon_name, [](char c) { return !std::isalnum(c) && c != '-'; });

    // Remove dashes from the start and end of the string
    icon_name.erase(icon_name.begin(), std::find_if(icon_name.begin(), icon_name.end(),
                                                    [](int ch) { return ch != '-'; }));
    icon_name.erase(
        std::find_if(icon_name.rbegin(), icon_name.rend(), [](int ch) { return ch != '-'; }).base(),
        icon_name.end());

    // Remove double dashes
    icon_name.erase(std::unique(icon_name.begin(), icon_name.end(),
                                [](char a, char b) { return a == '-' && b == '-'; }),
                    icon_name.end());

    return icon_name;
}

void DiscordImpl::UpdateGameStatus(std::string_view game_url, bool has_boxart) {
    Discord_RunCallbacks();
    // "The Legend of Zelda: Ocarina of Time" / "Playing on PhoenixEmu" / "elapsed 12:34".
    const std::string logo = LogoAsset();
    const std::string title = game_title;
    DiscordRichPresence presence{};
    presence.state = title.c_str();
    presence.details = "Playing on PhoenixEmu";
    presence.status_display_type = DiscordStatusDisplayType_State;
    presence.startTimestamp = game_start;
    if (has_boxart && !game_url.empty()) {
        // The game's cover is the large image, the PhoenixEmu logo the badge.
        const std::string art{game_url};
        presence.largeImageKey = art.c_str();
        presence.largeImageText = title.c_str();
        presence.smallImageKey = logo.c_str();
        presence.smallImageText = LogoText;
        Discord_UpdatePresence(&presence);
    } else {
        presence.largeImageKey = logo.c_str();
        presence.largeImageText = LogoText;
        Discord_UpdatePresence(&presence);
    }
}

void DiscordImpl::Update() {
    if (!initialized) {
        return;
    }
    Discord_RunCallbacks();
    if (lookup.joinable()) {
        lookup.join();
    }
    if (system.IsPoweredOn()) {
        system.GetAppLoader().ReadTitle(game_title);
        game_start = Now();
        // Shown at once with the logo; the game's box art replaces it when the lookup (a
        // network request, off this thread) finds one.
        UpdateGameStatus({}, false);
        // Art, first found: PhoenixEmu's own (dist/discord/<program id>.png in its repository),
        // then the boxart collection by name.
        u64 program_id{};
        system.GetAppLoader().ReadProgramId(program_id);
        std::vector<std::string> candidates{
            fmt::format("https://raw.githubusercontent.com/Darkfiredoom/PhoenixEmu/main/dist/"
                        "discord/{:016x}.png",
                        program_id),
            fmt::format("https://raw.githubusercontent.com/eden-emulator/boxart/refs/heads/master/"
                        "img/{}.png",
                        GetGameString(game_title)),
        };
        lookup = std::jthread([this, candidates = std::move(candidates)](std::stop_token stop) {
            for (const std::string& url : candidates) {
                if (stop.stop_requested()) {
                    return;
                }
                httplib::SSLClient client(url);
                client.set_connection_timeout(3);
                client.set_read_timeout(3);
                client.set_follow_location(true);
#ifdef PHOENIX_BUNDLED_OPENSSL
                client.load_ca_cert_store(kCert, sizeof(kCert));
#endif
                httplib::Request request{
                    .method = "HEAD",
                    .path = url,
                };
                const auto result = client.send(request);
                if (result && result->status == 200) {
                    if (!stop.stop_requested()) {
                        UpdateGameStatus(url, true);
                    }
                    return;
                }
            }
        });
        return;
    }

    const std::string logo = LogoAsset();
    DiscordRichPresence presence{};
    presence.largeImageKey = logo.c_str();
    presence.largeImageText = "PhoenixEmu is an emulator for the Nintendo Switch";
    presence.details = "Currently not in game | PhoenixEmu";
    presence.status_display_type = DiscordStatusDisplayType_State;
    presence.startTimestamp = Now();
    Discord_UpdatePresence(&presence);
}

} // namespace DiscordRPC
