// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

#include <fmt/format.h>

#include "common/logging.h"
#include "shader_recompiler/backend/spirv/emit_spirv.h"
#include "shader_recompiler/exception.h"
#include "shader_recompiler/frontend/ir/program.h"
#include "shader_recompiler/runtime_info.h"
#include "video_core/nx2_refused_shaders.h"
#include "video_core/renderer_vulkan/maxwell_to_vk.h"
#include "video_core/vulkan_common/vulkan_device.h"

namespace Vulkan {

/// Ocarina programs that hang NVIDIA's Linux driver when their accesses are routed differently (#619)
[[nodiscard]] constexpr bool HangsOnRoutes(u64 shader_hash) noexcept {
    return shader_hash == 0xf98012dc9a4465ffULL || shader_hash == 0xe78efceda31f97a8ULL;
}

/// Keeps the programs of HangsOnRoutes off the storage buffer array, before their info is copied
inline void KeepKnownRouting(Shader::IR::Program& program, u64 shader_hash) {
    if (HangsOnRoutes(shader_hash)) {
        program.info.storage_buffer_array = false;
    }
}

/// The stages whose accesses with one possible buffer go straight to it on NVIDIA. Searching every
/// bound buffer at each access took its driver 9 to 13 s per Ocarina tree pipeline, against 2 s,
/// and up to 4.5 s per vertex and fragment pipeline, against 1 s.
[[nodiscard]] constexpr bool RoutesSingleCandidates(Shader::Stage stage) noexcept {
    return stage == Shader::Stage::Compute || stage == Shader::Stage::Task ||
           stage == Shader::Stage::Mesh || stage == Shader::Stage::VertexB ||
           stage == Shader::Stage::Fragment;
}

/// Adjusts the SPIR-V emission profile when the Vulkan pipeline stage chains
/// VkPipelineShaderStageRequiredSubgroupSizeCreateInfoEXT{.requiredSubgroupSize = GuestWarpSize},
/// preventing Wave64 partition broadcasts (lane >= 32) on 32-wide stages.
inline Shader::Profile StageProfileForSubgroupSize(const Device& device, Shader::Profile profile,
                                                   const Shader::IR::Program& program,
                                                   const Shader::RuntimeInfo* runtime_info) {
    if (!device.IsExtSubgroupSizeControlSupported()) {
        return profile;
    }
    const auto& info = program.info;
    bool forces_guest_warp = false;
    if (runtime_info == nullptr) {
        const auto driver_id = device.GetDriverID();
        static const bool env_wave32 = [] {
            const char* value = std::getenv("EDEN_NX2_COMPUTE_WAVE32");
            return value != nullptr && value[0] == '1';
        }();
        const bool force_compute_wave32 = driver_id == VK_DRIVER_ID_AMD_PROPRIETARY ||
                                          driver_id == VK_DRIVER_ID_AMD_OPEN_SOURCE ||
                                          driver_id == VK_DRIVER_ID_MESA_RADV || env_wave32 ||
                                          Device::WarpExact();
        const bool uses_warp_ops = info.orders_warp_shared_memory || info.uses_subgroup_vote ||
                                   info.uses_subgroup_invocation_id ||
                                   info.uses_subgroup_shuffles || info.uses_subgroup_mask ||
                                   info.uses_quad_shuffles || info.uses_fswzadd ||
                                   info.uses_cooperative_matrix || force_compute_wave32;
        forces_guest_warp =
            uses_warp_ops && device.IsGuestWarpSizeSupported(VK_SHADER_STAGE_COMPUTE_BIT);
    } else if (runtime_info->mesh_as_compute) {
        const bool uses_warp_ops = info.orders_warp_shared_memory || info.uses_subgroup_vote ||
                                   info.uses_subgroup_invocation_id ||
                                   info.uses_subgroup_shuffles || info.uses_subgroup_mask ||
                                   info.uses_quad_shuffles || info.uses_fswzadd;
        forces_guest_warp =
            uses_warp_ops && device.IsGuestWarpSizeSupported(VK_SHADER_STAGE_COMPUTE_BIT);
    } else {
        const bool uses_warp_ops = info.orders_warp_shared_memory || info.uses_subgroup_vote ||
                                   info.uses_subgroup_invocation_id ||
                                   info.uses_subgroup_shuffles || info.uses_subgroup_mask;
        const VkShaderStageFlagBits stage_flag =
            info.is_task   ? VK_SHADER_STAGE_TASK_BIT_EXT
            : info.is_mesh ? VK_SHADER_STAGE_MESH_BIT_EXT
                           : MaxwellToVK::ShaderStage(program.stage);
        forces_guest_warp = uses_warp_ops && device.IsGuestWarpSizeSupported(stage_flag);
    }
    if (forces_guest_warp) {
        profile.warp_size_potentially_larger_than_guest = false;
        profile.max_subgroup_size = GuestWarpSize;
    }
    return profile;
}

/// Debugging: EDEN_NX2_SPIRV_OVERRIDE=<folder> uses <folder>/<shader hash>.spv in place of the
/// translated shader (an edited, recompiled copy of a dump with the same interface). Nothing
/// happens while the variable is unset.
inline void OverrideSpirv(u64 shader_hash, std::vector<u32>& code) {
    static const char* const folder = std::getenv("EDEN_NX2_SPIRV_OVERRIDE");
    if (folder == nullptr || folder[0] == '\0') {
        return;
    }
    static const std::unordered_set<u64> available_hashes = [] {
        std::unordered_set<u64> hashes;
        std::error_code ec;
        for (const auto& entry :
             std::filesystem::directory_iterator(std::filesystem::path{folder}, ec)) {
            if (ec || !entry.is_regular_file(ec)) {
                continue;
            }
            const auto path = entry.path();
            if (path.extension() != ".spv") {
                continue;
            }
            const std::string stem = path.stem().string();
            if (stem.size() != 16) {
                continue;
            }
            char* end = nullptr;
            const u64 parsed = std::strtoull(stem.c_str(), &end, 16);
            if (end == stem.c_str() + stem.size()) {
                hashes.insert(parsed);
            }
        }
        return hashes;
    }();
    if (!available_hashes.contains(shader_hash)) {
        return;
    }
    const std::filesystem::path path =
        std::filesystem::path{folder} / fmt::format("{:016x}.spv", shader_hash);
    std::ifstream file{path, std::ios::binary | std::ios::ate};
    if (!file) {
        return;
    }
    const auto size = static_cast<size_t>(file.tellg());
    if (size == 0 || size % sizeof(u32) != 0) {
        LOG_ERROR(Render_Vulkan, "SPIR-V override {} has a bad size", path.string());
        return;
    }
    std::vector<u32> replacement(size / sizeof(u32));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(replacement.data()), static_cast<std::streamsize>(size));
    if (!file) {
        return;
    }
    LOG_WARNING(Render_Vulkan, "SPIR-V override: shader {:016x} from {}", shader_hash,
                path.string());
    code = std::move(replacement);
}

inline std::vector<u32> EmitPipelineShader(const Shader::Profile& profile,
                                           const Shader::RuntimeInfo& runtime_info,
                                           Shader::IR::Program& program,
                                           Shader::Backend::Bindings& binding, u64 shader_hash,
                                           std::span<const u32> reference = {}) {
    std::vector<u32> code;
    try {
        code = Shader::Backend::SPIRV::EmitSPIRV(profile, runtime_info, program, binding);
    } catch (const Shader::Exception& exception) {
        VideoCore::Nx2RefusedShaders::Get().Note(
            {.shader_hash = shader_hash, .stage = program.stage}, exception.what());
        throw;
    }
    if (!reference.empty() && !std::ranges::equal(code, reference)) {
        LOG_ERROR(Render_Vulkan,
                  "Nx2Perf async_pipelines: shader {:016x} worker SPIR-V differs; "
                  "using GPU-thread SPIR-V",
                  shader_hash);
        code.assign(reference.begin(), reference.end());
    }
    OverrideSpirv(shader_hash, code);
    return code;
}

} // namespace Vulkan
