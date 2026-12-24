// SPDX-FileCopyrightText: 2026 PhoenixEmu contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>

#include <catch2/catch_test_macros.hpp>

#include "video_core/renderer_vulkan/maxwell_to_vk.h"

TEST_CASE("Vulkan: pipeline topology follows the tessellation stages", "[video_core][topology]") {
    using Vulkan::MaxwellToVK::PipelineTopology;
    static constexpr std::array topologies{
        VK_PRIMITIVE_TOPOLOGY_POINT_LIST,
        VK_PRIMITIVE_TOPOLOGY_LINE_LIST,
        VK_PRIMITIVE_TOPOLOGY_LINE_STRIP,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN,
        VK_PRIMITIVE_TOPOLOGY_LINE_LIST_WITH_ADJACENCY,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST_WITH_ADJACENCY,
        VK_PRIMITIVE_TOPOLOGY_PATCH_LIST,
    };
    for (const VkPrimitiveTopology topology : topologies) {
        CHECK(PipelineTopology(topology, true) == VK_PRIMITIVE_TOPOLOGY_PATCH_LIST);
        const VkPrimitiveTopology expected =
            topology == VK_PRIMITIVE_TOPOLOGY_PATCH_LIST ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST
                                                         : topology;
        CHECK(PipelineTopology(topology, false) == expected);
    }
}
