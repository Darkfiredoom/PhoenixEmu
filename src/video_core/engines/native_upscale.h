// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <initializer_list>
#include <optional>
#include <span>
#include <utility>

#include "common/common_types.h"

namespace Tegra::Engines {

template <typename Image, typename ReadImage, typename IsUpscalePair>
std::optional<u32> FindNativeUpscaleOutput(const std::optional<Image>& input,
                                         std::span<const u32> stores, ReadImage&& image,
                                         IsUpscalePair&& upscale_pair) {
    if (!input) return std::nullopt;
    for (const u32 store : stores) {
        if (upscale_pair(input, image(store), false)) return store;
    }
    return std::nullopt;
}

template <typename ReadImage, typename IsUpscalePair>
std::optional<std::pair<u32, u32>> FindNativeUpscaleSlots(
    std::span<const u32> reads, std::span<const u32> stores, ReadImage&& image,
    IsUpscalePair&& upscale_pair) {
    for (const u32 store : stores) {
        const auto to = image(store);
        for (const bool same_format : {true, false}) {
            std::optional<std::pair<u32, u32>> selected;
            u64 area{};
            for (const u32 read : reads) {
                const auto from = image(read);
                if (upscale_pair(from, to, same_format) &&
                    (!selected || u64{from->Width()} * from->Height() > area)) {
                    selected = std::pair{read, store};
                    area = u64{from->Width()} * from->Height();
                }
            }
            if (selected) {
                return selected;
            }
        }
    }
    return std::nullopt;
}

inline void FindNativeSrgbDecode(std::span<const u32> code, bool& threshold, bool& exponent) {
    for (size_t word = 0; word + 1 < code.size(); word += 4) {
        const u32 opcode = code[word] & 0xfff, immediate = code[word + 1];
        threshold |= (opcode == 0x434 && immediate == 0x292d292d) ||
                     (opcode == 0x80b && immediate == 0x3d25aee6);
        exponent |= (opcode == 0x832 && immediate == 0x40cc40cc) ||
                    (opcode == 0x820 && immediate == 0x4019999a);
    }
}

} // namespace Tegra::Engines
