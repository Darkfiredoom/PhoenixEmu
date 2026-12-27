// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

#include <fmt/format.h>

#include "video_core/buffer_cache/buffer_cache_base.h"
#include "video_core/nx2_perf.h"
#include "video_core/nx2_profile.h"
#include "video_core/renderer_vulkan/vk_buffer_cache.h"
#include "video_core/renderer_vulkan/vertex_repack.h"

#include "video_core/renderer_vulkan/maxwell_to_vk.h"
#include "video_core/renderer_vulkan/vk_gpu_cost.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_staging_buffer_pool.h"
#include "video_core/renderer_vulkan/vk_texel_buffer_range.h"
#include "video_core/renderer_vulkan/vk_update_descriptor.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/vulkan_common/vulkan_memory_allocator.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"
#include "video_core/texture_cache/util.h"

namespace Vulkan {
namespace {
/// TEST (EDEN_NX2_GPU_COST=2): Buffer::MarkUsage notes page ticks, DecideUploadOrder classifies.
const bool g_trace_uploads = GpuCost::TracesUploads();

void HostReadBarrier(vk::CommandBuffer cmdbuf) {
    const VkMemoryBarrier barrier{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
    };
    cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0,
                           barrier);
}

VkBufferCopy MakeBufferCopy(const VideoCommon::BufferCopy& copy) {
    return VkBufferCopy{
        .srcOffset = copy.src_offset,
        .dstOffset = copy.dst_offset,
        .size = copy.size,
    };
}

VkIndexType IndexTypeFromNumElements(const Device& device, u32 num_elements) {
    if (num_elements <= 0xff && device.IsExtIndexTypeUint8Supported()) {
        return VK_INDEX_TYPE_UINT8_EXT;
    }
    if (num_elements <= 0xffff) {
        return VK_INDEX_TYPE_UINT16;
    }
    return VK_INDEX_TYPE_UINT32;
}

size_t BytesPerIndex(VkIndexType index_type) {
    switch (index_type) {
    case VK_INDEX_TYPE_UINT8_EXT:
        return 1;
    case VK_INDEX_TYPE_UINT16:
        return 2;
    case VK_INDEX_TYPE_UINT32:
        return 4;
    default:
        ASSERT_MSG(false, "Invalid index type={}", index_type);
        return 1;
    }
}

vk::Buffer CreateBuffer(const Device& device, const MemoryAllocator& memory_allocator, u64 size,
                        VkDeviceSize sparse_alignment) {
    VkBufferUsageFlags flags =
        VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
        VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT |
        VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
        VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
        VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    if (device.IsExtTransformFeedbackSupported()) {
        flags |= VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_BUFFER_BIT_EXT;
    }
    if (device.IsExtConditionalRendering()) {
        flags |= VK_BUFFER_USAGE_CONDITIONAL_RENDERING_BIT_EXT;
    }
    if (device.IsBufferDeviceAddressSupported()) {
        flags |= VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    }
    const VkBufferCreateInfo buffer_ci = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .size = size,
        .usage = flags,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = nullptr,
    };
    if (sparse_alignment > 1) {
        return memory_allocator.CreateBuffer(buffer_ci, MemoryUsage::DeviceLocal, sparse_alignment);
    }
    return memory_allocator.CreateBuffer(
        buffer_ci, device.IsMoltenVK() ? MemoryUsage::Stream : MemoryUsage::DeviceLocal);
}
} // Anonymous namespace

Buffer::Buffer(BufferCacheRuntime& runtime_, VideoCommon::NullBufferParams null_params)
    : VideoCommon::BufferBase(null_params), runtime{&runtime_}, scheduler{&runtime_.scheduler} {
    if (runtime_.device.HasNullDescriptor()) {
        return;
    }
    device = &runtime_.device;
    buffer = runtime_.CreateNullBuffer();
    is_null = true;
    if (device->IsBufferDeviceAddressSupported()) {
        device_address = device->GetLogical().GetBufferDeviceAddress(*buffer);
    }
}

Buffer::Buffer(BufferCacheRuntime& runtime_, DAddr cpu_addr_, u64 size_bytes_,
               bool sparse_compatible_)
    : VideoCommon::BufferBase(cpu_addr_, size_bytes_), device{&runtime_.device}, runtime{&runtime_},
      scheduler{&runtime_.scheduler},
      buffer{CreateBuffer(*device, runtime_.memory_allocator, SizeBytes(),
                          runtime_.SparseAlignmentFor(sparse_compatible_))} {
    sparse_compatible = sparse_compatible_;
    if (runtime_.device.HasDebuggingToolAttached()) {
        buffer.SetObjectNameEXT(fmt::format("Buffer {:#x}", CpuAddr()).c_str());
    }
    if (device->IsBufferDeviceAddressSupported()) {
        device_address = device->GetLogical().GetBufferDeviceAddress(*buffer);
    }
}

std::pair<u64, u64> Buffer::LifetimeUse() const noexcept {
    return {static_cast<u64>(std::count(used_mib.begin(), used_mib.end(), true)), largest_use};
}

void Buffer::MarkUsage(u64 offset, u64 size) noexcept {
    const u64 tick = scheduler->CurrentTick();
    uses.Track(offset, size, tick);
    static const bool lifetime_use = [] {
        const char* const value = std::getenv("EDEN_NX2_BUFFER_USE");
        return value != nullptr && value[0] == '1';
    }();
    if (lifetime_use && size != 0 && (last_noted_use[0] != offset || last_noted_use[1] != size))
        [[unlikely]] {
        last_noted_use = {offset, size};
        largest_use = (std::max)(largest_use, size);
        if (used_mib.empty()) {
            used_mib.resize(static_cast<size_t>(SizeBytes() >> 20) + 1);
        }
        const size_t last = (std::min)(static_cast<size_t>((offset + size - 1) >> 20),
                                       used_mib.size() - 1);
        for (size_t mib = static_cast<size_t>(offset >> 20); mib <= last; ++mib) {
            used_mib[mib] = true;
        }
    }
    if (UploadReorderCheck* const check = UploadReorderCheck::Active()) [[unlikely]] {
        check->NoteUse(*buffer, offset, size, UploadReorderCheck::Source::Marked);
    }
    if (g_trace_uploads) [[unlikely]] {
        const std::array<u64, 3> use{offset, size, tick};
        if (std::ranges::find(noted_uses, use) != noted_uses.end() || size == 0) {
            return;
        }
        noted_uses[noted_cursor++ % noted_uses.size()] = use;
        if (use_ticks.empty()) {
            use_ticks.resize(static_cast<size_t>(SizeBytes() >> 12) + 1);
        }
        const size_t last = (std::min)(static_cast<size_t>((offset + size - 1) >> 12),
                                       use_ticks.size() - 1);
        for (size_t page = static_cast<size_t>(offset >> 12); page <= last; ++page) {
            use_ticks[page] = tick;
        }
    }
}

void Buffer::TrackUploadWrite(u64 offset, u64 size) noexcept {
    uses.Track(offset, size, scheduler->CurrentTick());
}

u64 Buffer::NewestUseTick(u64 offset, u64 size) const noexcept {
    u64 newest = 0;
    if (size == 0 || use_ticks.empty()) {
        return newest;
    }
    const size_t last =
        (std::min)(static_cast<size_t>((offset + size - 1) >> 12), use_ticks.size() - 1);
    for (size_t page = static_cast<size_t>(offset >> 12); page <= last; ++page) {
        newest = (std::max)(newest, use_ticks[page]);
    }
    return newest;
}

Buffer::TexelView Buffer::View(u32 offset, u32 size, VideoCore::Surface::PixelFormat format,
                               bool is_image) {
    if (!device) {
        // Null buffer supported, return a null descriptor
        return {};
    } else if (is_null) {
        // Null buffer not supported, adjust offset and size
        offset = 0;
        size = 0;
    }
    const auto [vk_format, features] = MaxwellToVK::TexelBufferFormat(*device, format, is_image);
    const u64 stamp = scheduler->CurrentTick();
    const u32 format_key = static_cast<u32>(vk_format);
    const auto is_free = [this](u64 last_use) { return scheduler->IsFree(last_use); };
    const auto retire = [this](vk::BufferView&& handle) {
        runtime->RetireTexelView(std::move(handle));
    };
    if (TexelView found = views.Find(offset, size, format_key, stamp)) {
        return found;
    }
    const VkBufferUsageFlags2CreateInfoKHR sampled_usage{
        .sType = VK_STRUCTURE_TYPE_BUFFER_USAGE_FLAGS_2_CREATE_INFO_KHR,
        .pNext = nullptr,
        .usage = VK_BUFFER_USAGE_2_UNIFORM_TEXEL_BUFFER_BIT_KHR,
    };
    const bool sampled_only =
        device->IsKhrMaintenance5Supported() &&
        !device->IsFormatSupported(vk_format, VK_FORMAT_FEATURE_STORAGE_TEXEL_BUFFER_BIT,
                                   FormatType::Buffer);
    VkResult result = VK_SUCCESS;
    // A failed creation sweeps as well and retries once. Once the driver's view table is full, this
    // is the only place the views the GPU has finished get dropped; without it the failure latches
    // even after every view here is free.
    for (u32 attempt = 0;; ++attempt) {
        try {
            auto view = device->GetLogical().CreateBufferView({
                .sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO,
                .pNext = sampled_only ? &sampled_usage : nullptr,
                .flags = 0,
                .buffer = *buffer,
                .format = vk_format,
                .offset = offset,
                .range = size,
            });
            return views.Insert(offset, size, format_key, stamp, std::move(view), is_free, retire);
        } catch (const vk::Exception& exception) {
            result = exception.GetResult();
        }
        if (result == VK_ERROR_DEVICE_LOST || attempt != 0 ||
            views.Sweep(stamp, is_free, retire) == 0) {
            break;
        }
    }
    static std::atomic<u32> logged{};
    if (logged.fetch_add(1, std::memory_order_relaxed) < 32 || result == VK_ERROR_DEVICE_LOST) {
        LOG_ERROR(Render_Vulkan,
                  "vkCreateBufferView failed: VkResult={} buffer={:#x} format={} offset={} "
                  "range={} views on the buffer={}",
                  static_cast<s32>(result), reinterpret_cast<u64>(*buffer),
                  static_cast<s32>(vk_format), offset, size, views.Size());
    }
    if (result == VK_ERROR_DEVICE_LOST) {
        device->ReportLoss();
    }
    return {};
}

class QuadIndexBuffer {
public:
    QuadIndexBuffer(const Device& device_, MemoryAllocator& memory_allocator_,
                    Scheduler& scheduler_, StagingBufferPool& staging_pool_, u32 vertex_step_,
                    bool provoke_last_)
        : device{device_}, memory_allocator{memory_allocator_}, scheduler{scheduler_},
          staging_pool{staging_pool_}, vertex_step{vertex_step_}, provoke_last{provoke_last_} {}

    virtual ~QuadIndexBuffer() = default;

    void UpdateBuffer(u32 num_indices_) {
        while (!retired_buffers.empty() && scheduler.IsFree(retired_buffers.front().first)) {
            retired_buffers.erase(retired_buffers.begin());
        }
        if (num_indices_ <= num_indices) {
            return;
        }

        // Commands recorded so far may still use the old buffer: it stays until the GPU is past
        // them. Waiting for the GPU here stalled the thread ~150 ms in the middle of a load.
        if (buffer) {
            retired_buffers.emplace_back(scheduler.CurrentTick(), std::move(buffer));
        }

        // Grown by at least half, so that a draw count creeping up doesn't redo this every time.
        num_indices = (std::max)(num_indices_, num_indices + num_indices / 2);
        index_type = IndexTypeFromNumElements(device, num_indices);

        const u32 num_quads = GetQuadsNum(num_indices);
        const u32 num_triangle_indices = num_quads * 6;
        const size_t bytes_per_index = BytesPerIndex(index_type);
        const size_t size_bytes = num_triangle_indices * bytes_per_index * vertex_step;
        const VkBufferCreateInfo buffer_ci = {
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .size = size_bytes,
            .usage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .queueFamilyIndexCount = 0,
            .pQueueFamilyIndices = nullptr,
        };
        buffer = memory_allocator.CreateBuffer(buffer_ci, MemoryUsage::DeviceLocal);
        if (device.HasDebuggingToolAttached()) {
            buffer.SetObjectNameEXT("Quad LUT");
        }

        const bool host_visible = buffer.IsHostVisible();
        const StagingBufferRef staging = [&] {
            if (host_visible) {
                return StagingBufferRef{};
            }
            return staging_pool.Request(size_bytes, MemoryUsage::Upload);
        }();

        u8* staging_data = host_visible ? buffer.Mapped().data() : staging.mapped_span.data();
        const size_t quad_size = bytes_per_index * 6;

        for (u32 first = 0; first < vertex_step; ++first) {
            for (u32 quad = 0; quad < num_quads; ++quad) {
                MakeAndUpdateIndices(staging_data, quad_size, quad, first);
                staging_data += quad_size;
            }
        }

        if (!host_visible) {
            scheduler.RequestOutsideRenderPassOperationContext();
            scheduler.Record([src_buffer = staging.buffer, src_offset = staging.offset,
                              dst_buffer = *buffer, size_bytes](vk::CommandBuffer cmdbuf) {
                const VkBufferCopy copy{
                    .srcOffset = src_offset,
                    .dstOffset = 0,
                    .size = size_bytes,
                };
                const VkBufferMemoryBarrier write_barrier{
                    .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
                    .pNext = nullptr,
                    .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                    .dstAccessMask = VK_ACCESS_INDEX_READ_BIT,
                    .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                    .buffer = dst_buffer,
                    .offset = 0,
                    .size = size_bytes,
                };
                cmdbuf.CopyBuffer(src_buffer, dst_buffer, copy);
                cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT,
                                       VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, 0, write_barrier);
            });
        } else {
            buffer.Flush();
        }
    }

    void BindBuffer(u32 first) {
        const VkIndexType index_type_ = index_type;
        const size_t sub_first_offset =
            static_cast<size_t>(first % vertex_step) * GetQuadsNum(num_indices);
        const size_t offset =
            (sub_first_offset + first / vertex_step) * 6ULL * BytesPerIndex(index_type);
        scheduler.Record([buffer_ = *buffer, index_type_, offset](vk::CommandBuffer cmdbuf) {
            cmdbuf.BindIndexBuffer(buffer_, offset, index_type_);
        });
    }

protected:
    virtual u32 GetQuadsNum(u32 num_indices) const = 0;

    virtual void MakeAndUpdateIndices(u8* staging_data, size_t quad_size, u32 quad, u32 first) = 0;

    const Device& device;
    MemoryAllocator& memory_allocator;
    Scheduler& scheduler;
    StagingBufferPool& staging_pool;
    const u32 vertex_step;
    const bool provoke_last;

    vk::Buffer buffer{};
    std::vector<std::pair<u64, vk::Buffer>> retired_buffers; ///< GPU tick that frees each one
    MemoryCommit memory_commit{};
    VkIndexType index_type{};
    u32 num_indices = 0;
};

class QuadArrayIndexBuffer : public QuadIndexBuffer {
public:
    QuadArrayIndexBuffer(const Device& device_, MemoryAllocator& memory_allocator_,
                         Scheduler& scheduler_, StagingBufferPool& staging_pool_, bool provoke_last_)
        : QuadIndexBuffer(device_, memory_allocator_, scheduler_, staging_pool_, 4, provoke_last_) {}

    ~QuadArrayIndexBuffer() = default;

private:
    u32 GetQuadsNum(u32 num_indices_) const override {
        return num_indices_ / 4;
    }

    template <typename T>
    std::array<T, 6> MakeIndices(u32 quad, u32 first) const {
        auto indices = provoke_last ? std::array<T, 6>{3, 0, 1, 3, 1, 2}
                                    : std::array<T, 6>{0, 1, 2, 0, 2, 3};
        for (T& index : indices) {
            index = static_cast<T>(first + index + quad * 4);
        }
        return indices;
    }

    void MakeAndUpdateIndices(u8* staging_data, size_t quad_size, u32 quad, u32 first) override {
        switch (index_type) {
        case VK_INDEX_TYPE_UINT8_EXT:
            std::memcpy(staging_data, MakeIndices<u8>(quad, first).data(), quad_size);
            break;
        case VK_INDEX_TYPE_UINT16:
            std::memcpy(staging_data, MakeIndices<u16>(quad, first).data(), quad_size);
            break;
        case VK_INDEX_TYPE_UINT32:
            std::memcpy(staging_data, MakeIndices<u32>(quad, first).data(), quad_size);
            break;
        default:
            ASSERT(false);
            break;
        }
    }
};

class QuadStripIndexBuffer : public QuadIndexBuffer {
public:
    QuadStripIndexBuffer(const Device& device_, MemoryAllocator& memory_allocator_,
                         Scheduler& scheduler_, StagingBufferPool& staging_pool_, bool provoke_last_)
        : QuadIndexBuffer(device_, memory_allocator_, scheduler_, staging_pool_, 2, provoke_last_) {}

    ~QuadStripIndexBuffer() = default;

private:
    u32 GetQuadsNum(u32 num_indices_) const override {
        return num_indices_ >= 4 ? (num_indices_ - 2) / 2 : 0;
    }

    template <typename T>
    std::array<T, 6> MakeIndices(u32 quad, u32 first) const {
        auto indices = provoke_last ? std::array<T, 6>{3, 1, 0, 3, 0, 2}
                                    : std::array<T, 6>{0, 3, 1, 0, 2, 3};
        for (T& index : indices) {
            index = static_cast<T>(first + index + quad * 2);
        }
        return indices;
    }

    void MakeAndUpdateIndices(u8* staging_data, size_t quad_size, u32 quad, u32 first) override {
        switch (index_type) {
        case VK_INDEX_TYPE_UINT8_EXT:
            std::memcpy(staging_data, MakeIndices<u8>(quad, first).data(), quad_size);
            break;
        case VK_INDEX_TYPE_UINT16:
            std::memcpy(staging_data, MakeIndices<u16>(quad, first).data(), quad_size);
            break;
        case VK_INDEX_TYPE_UINT32:
            std::memcpy(staging_data, MakeIndices<u32>(quad, first).data(), quad_size);
            break;
        default:
            ASSERT(false);
            break;
        }
    }
};

BufferCacheRuntime::BufferCacheRuntime(const Device& device_, MemoryAllocator& memory_allocator_,
                                       Scheduler& scheduler_, StagingBufferPool& staging_pool_,
                                       GuestDescriptorQueue& guest_descriptor_queue_,
                                       ComputePassDescriptorQueue& compute_pass_descriptor_queue,
                                       DescriptorPool& descriptor_pool)
    : device{device_}, memory_allocator{memory_allocator_}, scheduler{scheduler_},
      staging_pool{staging_pool_}, guest_descriptor_queue{guest_descriptor_queue_},
      quad_index_pass(device, scheduler, descriptor_pool, staging_pool,
                      compute_pass_descriptor_queue),
      multi_range_buffers(device_), reorder_check{UploadReorderCheck::Create(scheduler_)} {
    const VkDriverIdKHR driver_id = device.GetDriverID();
    const bool enable_vertex_repack = VertexRepackEnabled();
    LOG_INFO(Render_Vulkan, "69-byte vertex layout repacking {} ({})",
             enable_vertex_repack ? "enabled" : "disabled",
             "portable Vulkan layout fallback");
    static_vertex_repack =
        StaticVertexRepackEnabled(device.GetMinVertexInputBindingStrideAlignment());
    LOG_INFO(Render_Vulkan, "Vertex repacking without dynamic vertex input {}",
             static_vertex_repack ? "enabled" : "disabled");
    if (enable_vertex_repack) {
        vertex_repack_pass = std::make_unique<VertexRepackPass>(
            device, scheduler, descriptor_pool, staging_pool, compute_pass_descriptor_queue);
    }
    limit_dynamic_storage_buffers = driver_id == VK_DRIVER_ID_QUALCOMM_PROPRIETARY ||
                                    driver_id == VK_DRIVER_ID_ARM_PROPRIETARY;
    if (limit_dynamic_storage_buffers) {
        // Guest storage buffers are bound as plain VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, so the
        // per-stage limit applies, not the much lower dynamic one (16 on Adreno 830, which left
        // Ocarina of Time's compute shaders with half their buffers unbound).
        max_dynamic_storage_buffers = device.GetMaxPerStageDescriptorStorageBuffers();
    }
    if (device.SupportsUint8Indices()) {
        uint8_pass = std::make_unique<Uint8Pass>(device, scheduler, descriptor_pool, staging_pool,
                                                 compute_pass_descriptor_queue);
    }
    for (const bool provoke_last : {false, true}) {
        quad_array_index_buffers[provoke_last] = std::make_shared<QuadArrayIndexBuffer>(
            device_, memory_allocator_, scheduler_, staging_pool_, provoke_last);
        quad_strip_index_buffers[provoke_last] = std::make_shared<QuadStripIndexBuffer>(
            device_, memory_allocator_, scheduler_, staging_pool_, provoke_last);
    }
}

u32 BufferCacheRuntime::SetVertexRepackLayout(const Tegra::Engines::Maxwell3D::Regs& regs,
                                            bool dynamic_input) {
    const u32 old_mask = vertex_repack_mask;
    const bool input_supported = VertexRepackInputSupported(dynamic_input, static_vertex_repack);
    vertex_repack_mask = vertex_repack_pass && input_supported ? VertexRepackMask(regs) : 0;
    if (vertex_repack_mask != old_mask) {
        LOG_DEBUG(Render_Vulkan, "Vertex repack selection: mask={:#x}, dynamic_input={}",
                  vertex_repack_mask, dynamic_input);
    }
    return old_mask ^ vertex_repack_mask;
}

StagingBufferRef BufferCacheRuntime::UploadStagingBuffer(size_t size) {
    return staging_pool.Request(size, MemoryUsage::Upload);
}

StagingBufferRef BufferCacheRuntime::DownloadStagingBuffer(size_t size, bool deferred) {
    return staging_pool.Request(size, MemoryUsage::Download, deferred);
}

void BufferCacheRuntime::FreeDeferredStagingBuffer(StagingBufferRef& ref) {
    staging_pool.FreeDeferred(ref);
}

u64 BufferCacheRuntime::GetDeviceLocalMemory() const {
    return device.GetDeviceLocalMemory();
}

u64 BufferCacheRuntime::GetDeviceMemoryUsage() const {
    return device.GetDeviceMemoryUsage();
}

bool BufferCacheRuntime::CanReportMemoryUsage() const {
    return device.CanReportMemoryUsage();
}

u32 BufferCacheRuntime::GetUniformBufferAlignment() const {
    return static_cast<u32>(device.GetUniformBufferAlignment());
}

u32 BufferCacheRuntime::GetStorageBufferAlignment() const {
    return static_cast<u32>(device.GetStorageBufferAlignment());
}

u64 BufferCacheRuntime::GetMaxStorageBufferRange() const {
    return device.GetMaxStorageBufferRange();
}

void BufferCacheRuntime::TickFrame(
    [[maybe_unused]] Common::SlotVector<Buffer>& slot_buffers) noexcept {
    // Buffers' uses need no reset: they are kept by submission (VideoCommon::SubmissionUses).
    const u64 tick = scheduler.CurrentTick();
    const u64 completed_tick = scheduler.GetMasterSemaphore().KnownGpuTick();
    multi_range_buffers.TickFrame(scheduler, tick, completed_tick);
    for (auto it = retired_sparse_sources.rbegin();
         it != retired_sparse_sources.rend() && !it->tick; ++it) {
        it->tick = tick;
    }
    while (!retired_sparse_sources.empty() &&
           *retired_sparse_sources.front().tick <= completed_tick) {
        retired_sparse_sources.pop_front();
    }
    retired_texel_views.Tick();
}

bool BufferCacheRuntime::RetireBufferIfSparseSource(Buffer& buffer) {
    if (!multi_range_buffers.DropOwner(scheduler, buffer.Handle())) {
        return false;
    }
    retired_sparse_sources.push_back({.buffer = std::move(buffer)});
    return true;
}

u64 BufferCacheRuntime::CurrentTick() {
    return scheduler.CurrentTick();
}

bool BufferCacheRuntime::IsFree(u64 tick) {
    return scheduler.IsFree(tick);
}

void BufferCacheRuntime::Wait(u64 tick) {
    scheduler.Wait(tick);
}

void BufferCacheRuntime::WaitSubmittedTick(u64 tick) {
    auto& master = scheduler.GetMasterSemaphore();
    if (master.IsFree(tick)) {
        return;
    }
    // The split's front waits for the GPU: the back runs meanwhile what the front sent, also the
    // entries since the front's last publish, which it does not see yet (fewer than 256 words).
    auto& split = VideoCommon::GpuSplit::Get();
    const bool front = !VideoCommon::GpuSplit::OnBackThread() && split.Active();
    if (front) {
        split.Publish();
    }
    // The copy's submission may be deferred (Scheduler::DeferFlush): the split's front asks the
    // back for it rather than waiting for the back's next submission. If the back has stopped,
    // nothing else uses the scheduler and Wait submits it.
    if (!scheduler.IsSubmitted(tick) && front) {
        VideoCommon::Nx2Profile::Scope scope{VideoCommon::Nx2Profile::Zone::ListSubmitWait};
        if (!scheduler.WaitSubmitted(tick)) {
            scheduler.Wait(tick);
            return;
        }
    }
    VideoCommon::Nx2Profile::Scope scope{VideoCommon::Nx2Profile::Zone::ListGpuWait};
    master.Wait(tick);
}

void BufferCacheRuntime::Finish(std::source_location location) {
    scheduler.Finish({}, {}, location);
}

void BufferCacheRuntime::FinishForHostRead(std::source_location location) {
    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record(HostReadBarrier);
    scheduler.Finish({}, {}, location);
}

u64 BufferCacheRuntime::SubmitForHostRead() {
    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record(HostReadBarrier);
    return scheduler.Flush();
}

u64 BufferCacheRuntime::QueueForHostRead() {
    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record(HostReadBarrier);
    const u64 tick = scheduler.CurrentTick();
    if (!scheduler.DeferFlush()) {
        scheduler.Flush();
    }
    return tick;
}

void BufferCacheRuntime::WaitForHostRead(u64 tick) {
    if (scheduler.IsFree(tick)) {
        return;
    }
    // A queued tick may not be submitted yet. Only the split's back submits: other threads ask it
    // to, as for fences (InnerFence::Wait). On the back, and once it has stopped, Wait submits it.
    if (!scheduler.IsSubmitted(tick) && VideoCommon::GpuSplit::Get().Active() &&
        !VideoCommon::GpuSplit::OnBackThread() && scheduler.WaitSubmitted(tick)) {
        scheduler.GetMasterSemaphore().Wait(tick);
        return;
    }
    scheduler.Wait(tick);
}

bool BufferCacheRuntime::IsFreeNow(u64 tick) {
    if (scheduler.IsFree(tick)) {
        return true;
    }
    if (!scheduler.IsSubmitted(tick)) {
        return false;
    }
    scheduler.GetMasterSemaphore().Refresh();
    return scheduler.IsFree(tick);
}

u64 BufferCacheRuntime::TraceMark() {
    return scheduler.TraceMark();
}

VideoCommon::ReadTrace::Counts BufferCacheRuntime::TraceCounts() const {
    return scheduler.TraceCounts();
}

void BufferCacheRuntime::TraceCountWork(bool dispatch) {
    scheduler.TraceCountWork(dispatch);
}

VideoCommon::UploadOrder BufferCacheRuntime::DecideUploadOrder(
    Buffer& buffer, std::span<const VideoCommon::BufferCopy> copies) {
    VideoCommon::UploadOrder order{};
    if (!Settings::values.disable_buffer_reorder) {
        order = VideoCommon::DecideUploadOrder(buffer.Uses(), copies, scheduler.CurrentTick());
    }
    if (g_trace_uploads) [[unlikely]] {
        TraceUpload(buffer, copies, order.reorder);
    }
    // An upload of these bytes later in this submission must run after this one: in order.
    for (const VideoCommon::BufferCopy& copy : copies) {
        buffer.TrackUploadWrite(copy.dst_offset, copy.size);
    }
    return order;
}

void BufferCacheRuntime::TraceUpload(const Buffer& buffer,
                                     std::span<const VideoCommon::BufferCopy> copies,
                                     bool reordered) {
    // TEST (EDEN_NX2_GPU_COST): where the destination's last use was when an upload has to run
    // in order (main command buffer, ends the render pass). The usage bits only clear when the
    // whole buffer is idle at a frame's end (TickFrame).
    enum Class : size_t { Reordered, LastUseDone, InFlight, ThisCommandBuffer, NoTick, Count };
    static constexpr std::array<const char*, Count> names{
        "reorderable (upload command buffer)", "in order, last use of its pages done",
        "in order, last use submitted, not done", "in order, used in this command buffer",
        "in order, no use noted"};
    struct Totals {
        std::array<u64, Count> count{};
        std::array<u64, Count> bytes{};
        std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    };
    static std::mutex mutex;
    static Totals totals;
    u64 newest = 0;
    u64 bytes = 0;
    for (const VideoCommon::BufferCopy& copy : copies) {
        newest = (std::max)(newest, buffer.NewestUseTick(copy.dst_offset, copy.size));
        bytes += copy.size;
    }
    const auto done = [&] {
        if (scheduler.IsFree(newest)) {
            return true;
        }
        scheduler.GetMasterSemaphore().Refresh();
        return scheduler.IsFree(newest);
    };
    const Class kind = reordered                           ? Reordered
                       : newest == 0                       ? NoTick
                       : newest >= scheduler.CurrentTick() ? ThisCommandBuffer
                       : !done()                           ? InFlight
                                                           : LastUseDone;
    std::scoped_lock lock{mutex};
    ++totals.count[kind];
    totals.bytes[kind] += bytes;
    const auto now = std::chrono::steady_clock::now();
    if (now - totals.start < std::chrono::seconds{10}) {
        return;
    }
    const double seconds = std::chrono::duration<double>(now - totals.start).count();
    std::string line;
    for (size_t i = 0; i < Count; ++i) {
        line += fmt::format("{}{}: {:.0f}/s {:.0f} KiB/s", i == 0 ? "" : ", ", names[i],
                            static_cast<double>(totals.count[i]) / seconds,
                            static_cast<double>(totals.bytes[i]) / 1024.0 / seconds);
    }
    LOG_INFO(Render_Vulkan, "Uploads in {:.1f} s: {}", seconds, line);
    totals = {};
}

void BufferCacheRuntime::CopyBuffer(VkBuffer dst_buffer, VkBuffer src_buffer,
                                    std::span<const VideoCommon::BufferCopy> copies, bool barrier,
                                    VideoCommon::UploadOrder order, std::source_location location) {
    if (dst_buffer == VK_NULL_HANDLE || src_buffer == VK_NULL_HANDLE) {
        return;
    }
    const bool from_stream = src_buffer == staging_pool.StreamBuf();
    const bool reorder = from_stream && order.reorder;
    static constexpr VkMemoryBarrier READ_BARRIER{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
    };
    static constexpr VkMemoryBarrier WRITE_BARRIER{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
    };

    if (reorder_check) [[unlikely]] {
        // The upload's place against the uses before it, then the copy's own uses.
        if (from_stream) {
            reorder_check->CheckUpload(dst_buffer, copies,
                                       reorder ? order : VideoCommon::UploadOrder{}, location);
        }
        for (const VideoCommon::BufferCopy& copy : copies) {
            if (!from_stream) {
                reorder_check->NoteUse(src_buffer, copy.src_offset, copy.size,
                                       UploadReorderCheck::Source::CopyRead);
            }
            reorder_check->NoteUse(dst_buffer, copy.dst_offset, copy.size,
                                   UploadReorderCheck::Source::CopyWrite);
        }
    }

    // Measuring a popular game, this number never exceeds the specified size once data is warmed up
    boost::container::small_vector<VkBufferCopy, 8> vk_copies(copies.size());
    std::ranges::transform(copies, vk_copies.begin(), MakeBufferCopy);
    if (reorder) {
        // Ahead of this submission's work: no render pass ends for it. Recorded into the upload
        // command buffer with the submission's other reordered uploads when it is submitted.
        scheduler.RecordReorderedUpload(
            src_buffer, dst_buffer,
            std::span<const VkBufferCopy>(vk_copies.data(), vk_copies.size()), order.prior_tick);
        return;
    }

    scheduler.RequestOutsideRenderPassOperationContext(location);
    if (barrier && from_stream && !vk_copies.empty()) {
        // An upload in order, with these barriers. Runs of them (Ocarina of Time's inline writes
        // into GPU-written pages: ~600 a frame) go in one command between one pair of them.
        scheduler.RecordUpload(src_buffer, dst_buffer,
                               std::span<const VkBufferCopy>(vk_copies.data(), vk_copies.size()),
                               location);
        return;
    }
    scheduler.Record(
        [src_buffer, dst_buffer, vk_copies, barrier](vk::CommandBuffer cmdbuf) {
            if (barrier) {
                cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER,
                                       VK_PIPELINE_STAGE_TRANSFER_BIT, 0, READ_BARRIER);
            }
            cmdbuf.CopyBuffer(src_buffer, dst_buffer, vk_copies);
            if (barrier) {
                // Later transfers too: a reordered upload of the same bytes in a later
                // submission has no barrier of its own before it.
                cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT,
                                       vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER, 0,
                                       WRITE_BARRIER);
            }
        },
        location);
}

void BufferCacheRuntime::PreCopyBarrier() {
    static constexpr VkMemoryBarrier READ_BARRIER{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
    };
    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([](vk::CommandBuffer cmdbuf) {
        cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER, VK_PIPELINE_STAGE_TRANSFER_BIT,
                               0, READ_BARRIER);
    });
}

void BufferCacheRuntime::PostCopyBarrier() {
    static constexpr VkMemoryBarrier WRITE_BARRIER{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
    };
    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([](vk::CommandBuffer cmdbuf) {
        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT, vk::PIPELINE_STAGE_GRAPHICS_COMPUTE,
                               0, WRITE_BARRIER);
    });
}

void BufferCacheRuntime::ClearBuffer(VkBuffer dest_buffer, u32 offset, size_t size, u32 value) {
    if (dest_buffer == VK_NULL_HANDLE) {
        return;
    }
    NoteCheckUse(dest_buffer, offset, size, UploadReorderCheck::Source::Clear);
    static constexpr VkMemoryBarrier READ_BARRIER{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
    };
    static constexpr VkMemoryBarrier WRITE_BARRIER{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
    };

    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([dest_buffer, offset, size, value](vk::CommandBuffer cmdbuf) {
        cmdbuf.PipelineBarrier(vk::PIPELINE_STAGE_GRAPHICS_COMPUTE_TRANSFER, VK_PIPELINE_STAGE_TRANSFER_BIT,
                               0, READ_BARRIER);
        cmdbuf.FillBuffer(dest_buffer, offset, size, value);
        cmdbuf.PipelineBarrier(VK_PIPELINE_STAGE_TRANSFER_BIT, vk::PIPELINE_STAGE_GRAPHICS_COMPUTE,
                               0, WRITE_BARRIER);
    });
}

bool BufferCacheRuntime::BindMultiRangeStorageBuffer(u64 key, bool is_written) {
    if (multi_range_sources.empty() || multi_range_total == 0) {
        return false;
    }
    const MultiRangeRef ref = multi_range_buffers.Get(device, scheduler, memory_allocator, key,
                                                     multi_range_sources, multi_range_total);
    if (ref.handle == VK_NULL_HANDLE) {
        return false;
    }
    if (is_written && !ref.sparse) {
        return false;
    }
    if (ref.needs_gather) {
        PreCopyBarrier();
        VkDeviceSize dst_offset = 0;
        for (const MultiRangeSource& source : multi_range_sources) {
            const std::array<VideoCommon::BufferCopy, 1> copy{VideoCommon::BufferCopy{
                .src_offset = u64(source.offset),
                .dst_offset = u64(dst_offset),
                .size = size_t(source.size),
            }};
            CopyBuffer(ref.handle, source.handle, copy, false);
            dst_offset += source.size;
        }
        PostCopyBarrier();
        multi_range_buffers.MarkGathered(key);
    }
    guest_descriptor_queue.AddBuffer(ref.handle, ref.address, 0, ref.size);
    return true;
}

void BufferCacheRuntime::BindIndexBuffer(PrimitiveTopology topology, IndexFormat index_format,
                                         u32 first_index, u32 num_indices, VkBuffer buffer,
                                         u32 offset, [[maybe_unused]] u32 size, bool provoke_last) {
    NoteCheckUse(buffer, offset, size, UploadReorderCheck::Source::Index);
    VkIndexType vk_index_type = MaxwellToVK::IndexFormat(index_format);
    VkDeviceSize vk_offset = offset;
    VkBuffer vk_buffer = buffer;
    if (topology == PrimitiveTopology::Quads || topology == PrimitiveTopology::QuadStrip) {
        vk_index_type = VK_INDEX_TYPE_UINT32;
        std::tie(vk_buffer, vk_offset) =
            quad_index_pass.Assemble(index_format, num_indices, first_index, buffer, offset,
                                     topology == PrimitiveTopology::QuadStrip, provoke_last);
    } else if (vk_index_type == VK_INDEX_TYPE_UINT8_EXT && !device.IsExtIndexTypeUint8Supported()) {
        vk_index_type = VK_INDEX_TYPE_UINT16;
        if (uint8_pass) {
            std::tie(vk_buffer, vk_offset) = uint8_pass->Assemble(num_indices, buffer, offset);
        } else if (device.GetDriverID() == VK_DRIVER_ID_QUALCOMM_PROPRIETARY) {
            ReserveNullBuffer();
            vk_buffer = *null_buffer;
            vk_offset = 0;
        }
    }
    if (vk_buffer == VK_NULL_HANDLE) {
        // Vulkan doesn't support null index buffers. Replace it with our own null buffer.
        ReserveNullBuffer();
        vk_buffer = *null_buffer;
    }
    // The same index buffer is still bound in this command buffer (PR #161): skip the rebind.
    if (!VideoCommon::Nx2Perf::Verify()) {
        const u64 epoch = scheduler.RecordingEpoch();
        if (bound_index_valid && vk_buffer == bound_index_buffer &&
            vk_offset == bound_index_offset && vk_index_type == bound_index_type &&
            epoch == bound_index_epoch) {
            return;
        }
        bound_index_valid = true;
        bound_index_buffer = vk_buffer;
        bound_index_offset = vk_offset;
        bound_index_type = vk_index_type;
        bound_index_epoch = epoch;
    }
    scheduler.Record([vk_buffer, vk_offset, vk_index_type](vk::CommandBuffer cmdbuf) {
        cmdbuf.BindIndexBuffer(vk_buffer, vk_offset, vk_index_type);
    });
}

void BufferCacheRuntime::BindHostUint8IndexBuffer(std::span<const u8> indices) {
    bound_index_valid = false;
    const auto staging = staging_pool.Request(indices.size() * sizeof(u16), MemoryUsage::Upload);
    u16* const widened = reinterpret_cast<u16*>(staging.mapped_span.data());
    std::ranges::transform(indices, widened, [](u8 index) -> u16 { return index == 0xff ? 0xffff : index; });
    scheduler.Record([buffer = staging.buffer, offset = staging.offset](vk::CommandBuffer cmdbuf) {
        cmdbuf.BindIndexBuffer(buffer, offset, VK_INDEX_TYPE_UINT16);
    });
}

void BufferCacheRuntime::BindQuadIndexBuffer(PrimitiveTopology topology, u32 first, u32 count,
                                           bool provoke_last) {
    bound_index_valid = false;
    if (count < 4) {
        ReserveNullBuffer();
        scheduler.Record([this](vk::CommandBuffer cmdbuf) {
            cmdbuf.BindIndexBuffer(*null_buffer, 0, VK_INDEX_TYPE_UINT32);
        });
        return;
    }

    const auto& indices = topology == PrimitiveTopology::Quads
                              ? quad_array_index_buffers[provoke_last]
                              : quad_strip_index_buffers[provoke_last];
    indices->UpdateBuffer(first + count);
    indices->BindBuffer(first);
}

void BufferCacheRuntime::BindGeneratedIndexBuffer(const StagingBufferRef& indices) {
    bound_index_valid = false;
    scheduler.Record([buffer = indices.buffer, offset = indices.offset](vk::CommandBuffer cb) {
        cb.BindIndexBuffer(buffer, offset, VK_INDEX_TYPE_UINT32);
    });
}

void BufferCacheRuntime::BindVertexBuffer(u32 index, VkBuffer buffer, u32 offset, u32 size, u32 stride) {
    if (index >= device.GetMaxVertexInputBindings()) {
        return;
    }
    NoteCheckUse(buffer, offset, size, UploadReorderCheck::Source::Vertex);
    if (buffer != VK_NULL_HANDLE && size != 0 && IsVertexRepacked(index)) {
        const auto repacked =
            vertex_repack_pass->Assemble(buffer, offset, size, u64{offset} + size);
        if (!repacked) {
            return;
        }
        buffer = repacked->first;
        offset = static_cast<u32>(repacked->second);
        size = static_cast<u32>((u64{size} + 68) / 69 * 72);
        stride = 72;
    }
    if (device.IsExtExtendedDynamicStateSupported()) {
        scheduler.Record([index, buffer, offset, size, stride](vk::CommandBuffer cmdbuf) {
            const VkDeviceSize vk_offset = buffer != VK_NULL_HANDLE ? offset : 0;
            const VkDeviceSize vk_size = buffer != VK_NULL_HANDLE ? size : VK_WHOLE_SIZE;
            const VkDeviceSize vk_stride = stride;
            cmdbuf.BindVertexBuffers2EXT(index, 1, &buffer, &vk_offset, &vk_size, &vk_stride);
        });
    } else {
        if (!device.HasNullDescriptor() && buffer == VK_NULL_HANDLE) {
            ReserveNullBuffer();
            buffer = *null_buffer;
            offset = 0;
        }
        scheduler.Record([index, buffer, offset](vk::CommandBuffer cmdbuf) {
            cmdbuf.BindVertexBuffer(index, buffer, offset);
        });
    }
}

void BufferCacheRuntime::BindVertexBuffers(VideoCommon::HostBindings<Buffer>& bindings) {
    boost::container::static_vector<VkBuffer, VideoCommon::NUM_VERTEX_BUFFERS> buffer_handles(bindings.buffers.size());
    for (u32 i = 0; i < bindings.buffers.size(); ++i) {
        auto handle = bindings.buffers[i]->Handle();
        NoteCheckUse(handle, bindings.offsets[i], bindings.sizes[i],
                     UploadReorderCheck::Source::Vertex);
        if (handle == VK_NULL_HANDLE) {
            bindings.offsets[i] = 0;
            bindings.sizes[i] = VK_WHOLE_SIZE;
            if (!device.HasNullDescriptor()) {
                ReserveNullBuffer();
                handle = *null_buffer;
            }
        }
        buffer_handles[i] = handle;
        const u32 binding = bindings.min_index + i;
        if (handle != VK_NULL_HANDLE && IsVertexRepacked(binding) && bindings.strides[i] == 69 &&
            bindings.sizes[i] > 0) {
            const auto repacked = vertex_repack_pass->Assemble(
                handle, static_cast<u32>(bindings.offsets[i]), static_cast<u32>(bindings.sizes[i]),
                bindings.buffers[i]->SizeBytes());
            if (!repacked) {
                continue;
            }
            buffer_handles[i] = repacked->first;
            bindings.offsets[i] = repacked->second;
            bindings.sizes[i] = (bindings.sizes[i] + 68) / 69 * 72;
            bindings.strides[i] = 72;
            static bool reported = false;
            if (!reported) {
                LOG_INFO(Render_Vulkan, "GPU vertex repacking active: 69 -> 72 bytes");
                reported = true;
            }
        }
    }
    const u32 device_max = device.GetMaxVertexInputBindings();
    const u32 min_binding = (std::min)(bindings.min_index, device_max);
    const u32 max_binding = (std::min)(bindings.max_index, device_max);
    const u32 binding_count = max_binding - min_binding;
    if (binding_count == 0) {
        return;
    }
    if (device.IsExtExtendedDynamicStateSupported()) {
        scheduler.Record([bindings_ = std::move(bindings), buffer_handles_ = std::move(buffer_handles), binding_count](vk::CommandBuffer cmdbuf) {
            cmdbuf.BindVertexBuffers2EXT(bindings_.min_index, binding_count, buffer_handles_.data(), bindings_.offsets.data(), bindings_.sizes.data(), bindings_.strides.data());
        });
    } else {
        scheduler.Record([bindings_ = std::move(bindings), buffer_handles_ = std::move(buffer_handles), binding_count](vk::CommandBuffer cmdbuf) {
            cmdbuf.BindVertexBuffers(bindings_.min_index, binding_count, buffer_handles_.data(), bindings_.offsets.data());
        });
    }
}

void BufferCacheRuntime::BindTransformFeedbackBuffer(u32 index, VkBuffer buffer, u32 offset,
                                                     u32 size) {
    if (!device.IsExtTransformFeedbackSupported()) {
        // Already logged in the rasterizer
        return;
    }
    NoteCheckUse(buffer, offset, size, UploadReorderCheck::Source::TransformFeedback);
    if (buffer == VK_NULL_HANDLE) {
        // Vulkan doesn't support null transform feedback buffers.
        // Replace it with our own null buffer.
        ReserveNullBuffer();
        buffer = *null_buffer;
        offset = 0;
        size = 0;
    }
    scheduler.Record([index, buffer, offset, size](vk::CommandBuffer cmdbuf) {
        const VkDeviceSize vk_offset = offset;
        const VkDeviceSize vk_size = size;
        cmdbuf.BindTransformFeedbackBuffersEXT(index, 1, &buffer, &vk_offset, &vk_size);
    });
}

void BufferCacheRuntime::BindTransformFeedbackBuffers(VideoCommon::HostBindings<Buffer>& bindings) {
    if (!device.IsExtTransformFeedbackSupported()) {
        // Already logged in the rasterizer
        return;
    }
    boost::container::static_vector<VkBuffer, VideoCommon::NUM_VERTEX_BUFFERS> buffer_handles(bindings.buffers.size());
    for (u32 i = 0; i < bindings.buffers.size(); ++i) {
        auto handle = bindings.buffers[i]->Handle();
        NoteCheckUse(handle, bindings.offsets[i], bindings.sizes[i],
                     UploadReorderCheck::Source::TransformFeedback);
        if (handle == VK_NULL_HANDLE) {
            ReserveNullBuffer();
            handle = *null_buffer;
            bindings.offsets[i] = 0;
            bindings.sizes[i] = 0;
        }
        buffer_handles[i] = handle;
    }
    scheduler.Record([bindings_ = std::move(bindings), buffer_handles_ = std::move(buffer_handles)](vk::CommandBuffer cmdbuf) {
        cmdbuf.BindTransformFeedbackBuffersEXT(0, u32(buffer_handles_.size()), buffer_handles_.data(), bindings_.offsets.data(), bindings_.sizes.data());
    });
}

void BufferCacheRuntime::BindTexelBuffer(Buffer& buffer, u32 offset, u32 size,
                                         VideoCore::Surface::PixelFormat format, bool is_image) {
    if (format == VideoCore::Surface::PixelFormat::Invalid) {
        format = VideoCore::Surface::PixelFormat::R8_UNORM;
    }
    NoteCheckUse(buffer.Handle(), offset, size, UploadReorderCheck::Source::Texel);
    const auto [host_format, features] = MaxwellToVK::TexelBufferFormat(device, format, is_image);
    const u32 block_size = std::max<u32>(VideoCore::Surface::BytesPerBlock(format), 1U);
    const bool null_descriptor = device.HasNullDescriptor();
    Buffer* const dummy = null_descriptor ? nullptr : &NullTexelBuffer();
    const VkDeviceSize single_texel = block_size % 3 == 0 ? block_size / 3 : block_size;
    TexelBufferRequest request{
        .unmapped = buffer.IsNull(),
        .descriptor_buffer = guest_descriptor_queue.UsesDescriptorBuffer(),
        .null_descriptor = null_descriptor,
        .format_supported = device.IsFormatSupported(host_format, features, FormatType::Buffer),
        .offset = offset,
        .size = size,
        .buffer_size = buffer.SizeBytes(),
        .address = buffer.DeviceAddress(),
        .dummy_address = dummy ? dummy->DeviceAddress() : 0,
        .alignment = device.GetTexelBufferOffsetAlignment(single_texel),
        .block_size = block_size,
        .texels_per_block = 1,
        .max_elements = device.GetMaxTexelBufferElements(),
    };
    TexelBufferDescriptor choice = ChooseTexelBufferDescriptor(request);
    if (choice.source == TexelBufferSource::Guest) {
        if (request.descriptor_buffer) {
            guest_descriptor_queue.AddTexelBuffer(VK_NULL_HANDLE, {}, request.address,
                                                  choice.offset, choice.range, host_format);
            return;
        }
        const Buffer::TexelView view = buffer.View(static_cast<u32>(choice.offset),
                                                   static_cast<u32>(choice.range), format, is_image);
        if (view.handle != VK_NULL_HANDLE) {
            guest_descriptor_queue.AddTexelBuffer(view.handle, view.stamp);
            return;
        }
        request.unmapped = true;
        choice = ChooseTexelBufferDescriptor(request);
    } else if (!request.unmapped) {
        static std::atomic<u32> logged{};
        if (logged.fetch_add(1, std::memory_order_relaxed) < 32) {
            LOG_ERROR(Render_Vulkan,
                      "Invalid texel buffer binding: format={} offset={} size={} buffer_size={} "
                      "address={:#x} alignment={} max_elements={}",
                      static_cast<s32>(host_format), offset, size, request.buffer_size,
                      request.address, request.alignment, request.max_elements);
        }
    }
    switch (choice.source) {
    case TexelBufferSource::NullDescriptor:
        if (request.descriptor_buffer) {
            guest_descriptor_queue.AddTexelBuffer(VK_NULL_HANDLE, {}, 0, 0, 0,
                                                  VK_FORMAT_UNDEFINED);
        } else {
            guest_descriptor_queue.AddTexelBuffer(VK_NULL_HANDLE);
        }
        return;
    case TexelBufferSource::Dummy: {
        if (request.descriptor_buffer) {
            guest_descriptor_queue.AddTexelBuffer(VK_NULL_HANDLE, {}, request.dummy_address, 0,
                                                  choice.range, host_format);
            return;
        }
        const Buffer::TexelView view =
            dummy->View(0, static_cast<u32>(choice.range), format, is_image);
        if (view.handle != VK_NULL_HANDLE) {
            guest_descriptor_queue.AddTexelBuffer(view.handle, view.stamp);
            return;
        }
        break;
    }
    case TexelBufferSource::Guest:
    case TexelBufferSource::None:
        break;
    }
    guest_descriptor_queue.RejectTexelBuffer();
}

Buffer& BufferCacheRuntime::NullTexelBuffer() {
    if (!null_texel_buffer) {
        null_texel_buffer = std::make_unique<Buffer>(*this, VideoCommon::NullBufferParams{});
    }
    return *null_texel_buffer;
}

void BufferCacheRuntime::ReserveNullBuffer() {
    if (!null_buffer) {
        null_buffer = CreateNullBuffer();
    }
}

vk::Buffer BufferCacheRuntime::CreateNullBuffer() {
    VkBufferCreateInfo create_info{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .size = NullTexelBufferSize,
        .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                 VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
                 VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT |
                 VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = nullptr,
    };
    if (device.IsExtTransformFeedbackSupported()) {
        create_info.usage |= VK_BUFFER_USAGE_TRANSFORM_FEEDBACK_BUFFER_BIT_EXT;
    }
    if (device.IsBufferDeviceAddressSupported()) {
        create_info.usage |= VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    }
    vk::Buffer ret = memory_allocator.CreateBuffer(create_info, MemoryUsage::DeviceLocal);
    if (device.HasDebuggingToolAttached()) {
        ret.SetObjectNameEXT("Null buffer");
    }

    scheduler.RequestOutsideRenderPassOperationContext();
    scheduler.Record([buffer = *ret](vk::CommandBuffer cmdbuf) {
        cmdbuf.FillBuffer(buffer, 0, VK_WHOLE_SIZE, 0);
    });

    return ret;
}

} // namespace Vulkan
