// SPDX-FileCopyrightText: Copyright 2026 PhoenixEmu Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <chrono>
#include <filesystem>
#include <string>
#include <system_error>

namespace Tests {

/// A fresh folder under the system's temporary directory, removed when it goes out of scope.
class TempDir {
public:
    explicit TempDir(std::string name) {
        static std::atomic<unsigned> counter{0};
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = std::filesystem::temp_directory_path() /
                (std::move(name) + "-" + std::to_string(stamp) + "-" +
                 std::to_string(counter.fetch_add(1)));
        std::error_code error;
        std::filesystem::remove_all(path_, error);
        std::filesystem::create_directories(path_);
    }
    ~TempDir() {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const std::filesystem::path& Path() const {
        return path_;
    }
    operator const std::filesystem::path&() const {
        return path_;
    }
    std::filesystem::path operator/(const std::string& child) const {
        return path_ / child;
    }
    std::filesystem::path operator/(const char* child) const {
        return path_ / child;
    }

private:
    std::filesystem::path path_;
};

} // namespace Tests
