// SPDX-FileCopyrightText: 2026 PhoenixEmu contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>

namespace NupSpillTest {

/// Bytes of the spill files in `dir`. On Linux the spill file is unlinked while open, so it is
/// found through this process's open descriptors instead of the directory.
inline std::size_t SpillBytes(const std::filesystem::path& dir) {
    std::size_t total = 0;
#ifdef __linux__
    std::error_code ec;
    const std::string prefix = dir.string() + "/";
    for (const auto& entry : std::filesystem::directory_iterator("/proc/self/fd", ec)) {
        std::error_code link_ec;
        const auto target = std::filesystem::read_symlink(entry.path(), link_ec);
        if (link_ec || !target.string().starts_with(prefix)) {
            continue;
        }
        std::error_code size_ec;
        const auto size = std::filesystem::file_size(entry.path(), size_ec);
        if (!size_ec) {
            total += static_cast<std::size_t>(size);
        }
    }
#else
    // Windows directory entries can report a stale size for a file that is still open.
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        std::ifstream stream{entry.path(), std::ios::binary | std::ios::ate};
        total += static_cast<std::size_t>(stream.tellg());
    }
#endif
    return total;
}

} // namespace NupSpillTest
