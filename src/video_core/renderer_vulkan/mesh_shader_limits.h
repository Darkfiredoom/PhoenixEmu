// SPDX-FileCopyrightText: Copyright 2026 Orchid Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "common/common_types.h"
#include "shader_recompiler/frontend/ir/program.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"

namespace Vulkan {

struct MeshShaderLimitViolation {
    const char* name{};
    u64 declared{};
    u32 limit{};
};

MeshShaderLimitViolation CheckMeshShaderLimits(
    const Shader::IR::Program& program, const VkPhysicalDeviceMeshShaderPropertiesEXT& limits);

} // namespace Vulkan
