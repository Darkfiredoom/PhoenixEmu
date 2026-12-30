// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <exception>
#include <list>
#include <memory>
#include <string_view>
#include <utility>

#if defined(_M_X64) || defined(__x86_64__)
#include <immintrin.h>
#endif

#include "common/assert.h"
#include "common/scope_exit.h"
#include "common/settings.h"
#include "common/settings_enums.h"
#include "core/core.h"
#include "core/core_timing.h"
#include "core/gpu_dirty_memory_manager.h"
#include "core/frontend/emu_window.h"
#include "core/frontend/graphics_context.h"
#include "core/hle/service/nvdrv/nvdata.h"
#include "core/perf_stats.h"
#include "video_core/cdma_pusher.h"
#include "video_core/control/channel_state.h"
#include "video_core/control/scheduler.h"
#include "video_core/dma_pusher.h"
#include "video_core/due_composites.h"
#include "video_core/engines/fermi_2d.h"
#include "video_core/engines/kepler_compute.h"
#include "video_core/engines/kepler_memory.h"
#include "video_core/engines/maxwell_3d.h"
#include "video_core/nx2_fast_draw.h"
#include "video_core/engines/maxwell_dma.h"
#include "video_core/gpu.h"
#include "video_core/gpu_split.h"
#include "video_core/pending_maps.h"
#include "video_core/gpu_split.h"
#include "video_core/gpu_thread.h"
#include "video_core/gpu_timestamp.h"
#include "video_core/gpu_wait_stats.h"
#include "video_core/host1x/host1x.h"
#include "video_core/host1x/syncpoint_manager.h"
#include "video_core/memory_manager.h"
#include "video_core/nx2.h"
#include "video_core/nx2_read_trace.h"
#include "video_core/renderer_base.h"
#include "video_core/shader_notify.h"

namespace Tegra {

struct GPU::Impl {
    explicit Impl(Core::System& system_, bool is_async_, bool use_nvdec_)
        : system{system_}
        , use_nvdec{use_nvdec_}
        , shader_notify()
        , is_async{is_async_}
        , gpu_thread{system_}
    {}

    ~Impl() {
        NotifyShutdown();
        // Not in NotifyShutdown: guest threads still run then and may hold the cache locks an
        // unmap takes, and services queue more commands until they close.
        gpu_thread.DropQueuedCommands();
        // Rasterizer teardown flushes commands and invalidates the bound engine's dirty flags.
        // Keep channels, their scheduler references, and the graphics context alive until then.
        renderer.reset();
    }

    std::shared_ptr<Control::ChannelState> AllocateChannel() {
        std::shared_ptr<Control::ChannelState> channel_state;
        {
            std::scoped_lock lock{channel_mutex};
            channel_state = std::make_shared<Control::ChannelState>(new_channel_id++);
            channels.emplace(channel_state->bind_id, channel_state);
        }
        scheduler.DeclareChannel(channel_state);
        return channel_state;
    }

    void BindChannel(s32 channel_id) {
        if (bound_channel != channel_id) {
            {
                std::scoped_lock lock{channel_mutex};
                const auto it = channels.find(channel_id);
                ASSERT(it != channels.end());
                current_channel = it->second.get();
            }
            bound_channel = channel_id;
            renderer->ReadRasterizer()->BindChannel(*current_channel);
            if (closed_bound_channel != -1) {
                RetireChannel(std::exchange(closed_bound_channel, -1));
            }
        }
    }

    void InitChannel(Control::ChannelState& to_init, u64 program_id) {
        to_init.Init(system, program_id);
        to_init.BindRasterizer(renderer->ReadRasterizer());
        renderer->ReadRasterizer()->InitializeChannel(to_init);
    }

    void InitAddressSpace(Tegra::MemoryManager& memory_manager) {
        memory_manager.BindRasterizer(renderer->ReadRasterizer());
    }

    void ReleaseChannel(Control::ChannelState& to_release) {
        if (shutting_down.load(std::memory_order_relaxed)) {
            return;
        }
        gpu_thread.Run(
            [this, channel = to_release.bind_id] {
                if (scheduler.CloseChannel(channel)) {
                    ReleaseDispatchedChannel(channel);
                }
            },
            true, true);
    }

    void ReleaseDispatchedChannel(s32 channel) {
        // Unmaps following close still use the last bound channel's cache state.
        if (channel == bound_channel) {
            closed_bound_channel = channel;
            return;
        }
        RetireChannel(channel);
    }

    void RetireChannel(s32 channel) {
        std::shared_ptr<Control::ChannelState> retired;
        {
            std::scoped_lock lock{channel_mutex};
            const auto it = channels.find(channel);
            ASSERT(it != channels.end());
            retired = std::move(it->second);
            channels.erase(it);
        }
        if (retired->initialized) {
            renderer->ReadRasterizer()->ReleaseChannel(channel);
            // Address-space entries and cached renderer objects retain pointers into the channel.
            retired_channels.push_back(std::move(retired));
            LOG_DEBUG(HW_GPU, "Released cache state for GPU channel {}", channel);
        }
    }

    /// Binds a renderer to the GPU.
    void BindRenderer(std::unique_ptr<VideoCore::RendererBase> renderer_) {
        renderer = std::move(renderer_);
        system.Host1x().memory_manager.BindInterface(renderer->ReadRasterizer());
        system.Host1x().gmmu_manager.BindRasterizer(renderer->ReadRasterizer());
    }

    /// Flush all current written commands into the host GPU for execution.
    void FlushCommands() {
        renderer->ReadRasterizer()->FlushCommands();
    }

    /// Synchronizes CPU writes with Host GPU memory.
    void InvalidateGPUCache() {
        std::vector<std::pair<DAddr, u64>> writes;
        {
            // Gathered writes stay pending (ForEachPendingCpuWrite) until they are applied: a
            // download written to guest memory meanwhile on another thread (FinishRead) would
            // otherwise write the GPU's older bytes over them.
            std::scoped_lock lock{applying_writes_mutex};
            std::function<void(PAddr, size_t)> callback_writes(
                [&writes](PAddr address, size_t size) { writes.emplace_back(address, size); });
            system.GatherGPUDirtyMemory(callback_writes);
            if (writes.empty()) {
                return;
            }
            applying_writes.push_back(&writes);
        }
        // Also if OnCacheInvalidations throws: ForEachPendingCpuWrite must not reach `writes`
        // once it is gone.
        SCOPE_EXIT {
            std::scoped_lock lock{applying_writes_mutex};
            std::erase(applying_writes, &writes);
        };
        renderer->ReadRasterizer()->OnCacheInvalidations(writes);
    }

    void ForEachPendingCpuWrite(const std::function<void(DAddr, size_t)>& callback) {
        std::scoped_lock lock{applying_writes_mutex};
        for (auto& manager : system.GetGPUDirtyMemoryManager()) {
            manager.ForEachPending(callback);
        }
        for (const auto* writes : applying_writes) {
            for (const auto& [address, size] : *writes) {
                callback(address, size);
            }
        }
    }

    /// Signal the ending of command list.
    void OnCommandListEnd() {
        renderer->ReadRasterizer()->ReleaseFences(false);
        Settings::UpdateGPUAccuracy();
    }

    /// Request a host GPU memory flush from the CPU.
    template <typename Func>
    [[nodiscard]] u64 RequestSyncOperation(Func&& action) {
        std::unique_lock lck{sync_request_mutex};
        if (sync_requests_dropped) {
            return 0;
        }
        const u64 fence = ++last_sync_fence;
        sync_requests.emplace_back(std::forward<Func>(action));
        requested_sync_fence.store(fence, std::memory_order_release);
        return fence;
    }

    /// Obtains current flush request fence id.
    [[nodiscard]] u64 CurrentSyncRequestFence() const {
        return current_sync_fence.load(std::memory_order_relaxed);
    }

    /// Returns once the request of `fence` ran, or false if the GPU threads stopped or failed
    /// before it ran.
    bool WaitForSyncOperation(const u64 fence) {
        if (fence == 0) {
            return false;
        }
        if (current_sync_fence.load(std::memory_order_acquire) >= fence) {
            return true;
        }
        if (sync_requests_dropped.load(std::memory_order_acquire)) {
            return false;
        }
        for (int i = 0; i < 200; ++i) {
#if defined(_M_X64) || defined(__x86_64__)
            _mm_pause();
#else
            std::this_thread::yield();
#endif
            if (current_sync_fence.load(std::memory_order_acquire) >= fence) {
                return true;
            }
            if (sync_requests_dropped.load(std::memory_order_acquire)) {
                return false;
            }
        }
        std::unique_lock lck{sync_request_mutex};
        sync_request_cv.wait(lck, [this, fence] {
            return current_sync_fence.load(std::memory_order_acquire) >= fence ||
                   sync_requests_dropped.load(std::memory_order_acquire);
        });
        return current_sync_fence.load(std::memory_order_acquire) >= fence;
    }

    bool WaitForIdle() {
        const u64 request = VideoCommon::GpuWaitStats::Now();
        const u64 fence = RequestSyncOperation([] {});
        if (fence == 0) {
            return false;
        }
        gpu_thread.TickGPU(is_async);
        const bool ok = WaitForSyncOperation(fence);
        VideoCommon::GpuWaitStats::RecordSync(VideoCommon::GpuWaitStats::Site::Idle,
                                              VideoCommon::GpuWaitStats::Now() - request);
        return ok;
    }

    void FailSyncRequests(std::string_view reason) {
        {
            std::scoped_lock lock{sync_request_mutex};
            sync_requests_dropped = true;
            if (sync_request_failed.exchange(true, std::memory_order_acq_rel)) {
                return;
            }
        }
        sync_request_cv.notify_all();
        try {
            LOG_CRITICAL(HW_GPU, "Stopping emulation: GPU sync request failed: {}",
                         reason.substr(0, 512));
        } catch (...) {
            std::fputs("Stopping emulation: GPU sync request failed\n", stderr);
        }
        try {
            system.Exit();
        } catch (...) {
            std::fputs("Failed to notify the frontend of the GPU sync request error\n", stderr);
        }
    }

    /// Tick pending requests within the GPU.
    void TickWork() {
        // Every draw ticks: take the mutex only with a request queued. Each request run advances
        // current_sync_fence, so they match once all ran.
        if (requested_sync_fence.load(std::memory_order_acquire) ==
            current_sync_fence.load(std::memory_order_acquire)) {
            return;
        }
        std::unique_lock lck{sync_request_mutex};
        while (!sync_requests_dropped && !sync_requests.empty()) {
            auto request = std::move(sync_requests.front());
            sync_requests.pop_front();
            lck.unlock();
            try {
                VideoCommon::Nx2FastDraw::Break(VideoCommon::Nx2FastDraw::Reason::TickWork);
                request();
            } catch (const std::exception& e) {
                FailSyncRequests(e.what());
                return;
            } catch (...) {
                FailSyncRequests("unknown exception");
                return;
            }
            current_sync_fence.fetch_add(1, std::memory_order_release);
            lck.lock();
            sync_request_cv.notify_all();
        }
    }

    [[nodiscard]] u64 GetTicks() const {
        const bool nx2 = g_nx2_ampere.load(std::memory_order_relaxed);
        const auto kind = nx2 ? TitleTimestamps() : AmpereTimestamps::Ticks;
        const auto clock = Settings::values.gpu_clock.GetValue();
        if (kind == AmpereTimestamps::Durations) {
            return ReadGpuDurationTimestamp(system.CoreTiming(), clock);
        }
        return ReadGpuTimestamp(system.CoreTiming(), kind != AmpereTimestamps::Ticks, clock,
                                ampere_anchor.load(std::memory_order_relaxed));
    }

    /// The running title's timestamps (AmpereTimestampsFor). Known once the application process
    /// exists; until then (program id 0) calibrated nanoseconds are used.
    [[nodiscard]] AmpereTimestamps TitleTimestamps() const {
        auto known = title_timestamps.load(std::memory_order_relaxed);
        if (known == AmpereTimestamps::Unknown) {
            const u64 program_id = system.GetApplicationProcessProgramID();
            if (program_id == 0) {
                return AmpereTimestamps::Calibrated;
            }
            const auto found = AmpereTimestampsFor(program_id);
            if (title_timestamps.compare_exchange_strong(known, found, std::memory_order_relaxed)) {
                known = found;
            }
        }
        return known;
    }

    void RendererFrameEndNotify() {
        ampere_anchor.store(
            AmpereAnchor::At(static_cast<u64>(system.CoreTiming().GetGlobalTimeNs().count()),
                             Settings::values.gpu_clock.GetValue()),
            std::memory_order_relaxed);
        system.GetPerfStats().EndGameFrame();
    }

    /// Performs any additional setup necessary in order to begin GPU emulation.
    /// This can be used to launch any necessary threads and register any necessary
    /// core timing events.
    void Start() {
        Settings::UpdateGPUAccuracy();
        // With the GPU thread split, its back runs a sync operation a guest thread waits for as
        // soon as it asks (OnCPURead).
        VideoCommon::GpuSplit::Get().SetTickHook(
            [](void* argument) { static_cast<Impl*>(argument)->TickWork(); }, this);
        gpu_thread.StartThread(*renderer, renderer->Context(), scheduler);
    }

    void NotifyShutdown() {
        shutting_down.store(true, std::memory_order_relaxed);
        gpu_thread.NotifyShutdown();
        VideoCommon::GpuSplit::Get().SetTickHook(nullptr, nullptr);
        {
            // The GPU threads stopped: no sync operation runs anymore. Guest threads still run
            // until the kernel suspends them, and one waiting for a read's flush (OnCPURead)
            // would wait forever, in host code where the kernel cannot suspend it
            // (KernelCore::SuspendEmulation then waits for it forever). Drop the requests, which
            // may refer to their waiters' frames, and release the waiters.
            std::scoped_lock requests_lock{sync_request_mutex};
            sync_requests.clear();
            sync_requests_dropped = true;
        }
        sync_request_cv.notify_all();
        std::unique_lock lk{sync_mutex};
        sync_cv.notify_all();
    }

    /// Obtain the CPU Context
    void ObtainContext() {
        if (!cpu_context) {
            cpu_context = renderer->GetRenderWindow().CreateSharedContext();
        }
        cpu_context->MakeCurrent();
    }

    /// Release the CPU Context
    void ReleaseContext() {
        cpu_context->DoneCurrent();
    }

    /// Push GPU command entries to be processed
    void PushGPUEntries(s32 channel, Tegra::CommandList&& entries) {
        gpu_thread.SubmitList(channel, std::move(entries), is_async);
    }

    void RunInOrder(std::function<void()>&& func) {
        gpu_thread.Run(std::move(func), is_async);
    }

    void MapInOrder(GPUVAddr gpu_addr, u64 size, std::function<void()>&& func) {
        const u64 id = pending_maps.Add(gpu_addr, size);
        gpu_thread.Run(
            [this, id, func = std::move(func)] {
                func();
                pending_maps.Remove(id);
            },
            is_async, true);
    }

    bool IsMapPending(GPUVAddr gpu_addr, u64 size) const {
        return pending_maps.Overlaps(gpu_addr, size);
    }

    /// Notify rasterizer that any caches of the specified region should be flushed to Switch memory
    void FlushRegion(DAddr addr, u64 size) {
        gpu_thread.FlushRegion(addr, size, is_async);
    }

    VideoCore::RasterizerDownloadArea OnCPURead(DAddr addr, u64 size) {
        if (sync_request_failed.load(std::memory_order_acquire)) {
            return {};
        }
        namespace Stats = VideoCommon::GpuWaitStats;
        const size_t core = system.GetCurrentHostThreadID();
        const u64 check_start = Stats::Now();
        auto raster_area = renderer->ReadRasterizer()->GetFlushArea(addr, size);
        const u64 request = Stats::Now();
        Stats::AddAreaCheck(core, request - check_start);
        if (raster_area.preemtive) {
            return raster_area;
        }
        raster_area.preemtive = true;
        // A guest CPU read of GPU-written memory (reactive flushing): count them, they decide
        // whether buffer data must be copied back at every fence (EDEN_NX2_BUFFER_DOWNLOADS).
        if (static std::atomic<u64> reads{};
            (reads.fetch_add(1, std::memory_order_relaxed) & 1023) == 0) {
            LOG_DEBUG(HW_GPU, "CPU read of GPU-written memory [{:#x}, {:#x}) ({} so far)",
                      raster_area.start_address, raster_area.end_address,
                      reads.load(std::memory_order_relaxed));
        }
        // Filled on the GPU thread while this thread waits for it.
        Stats::FlushTiming timing{};
        // TEST (EDEN_NX2_READ_TRACE): this read on the host GPU's timeline.
        namespace ReadTrace = VideoCommon::ReadTrace;
        const bool traced = ReadTrace::Enabled();
        ReadTrace::Read trace{};
        if (traced) [[unlikely]] {
            trace.area = raster_area.start_address;
            trace.in_flight = raster_area.in_flight;
            trace.request = request;
            renderer->ReadRasterizer()->TraceRead(trace, ReadTrace::Step::Request);
        }
        // In flight: an earlier read's downloads cover the area, only FinishRead is left.
        if (!raster_area.in_flight) {
            const u64 fence = RequestSyncOperation([this, raster_area, &timing]() {
                timing.start = Stats::Now();
                const Stats::HostWaits host_before = Stats::t_host_waits;
                const u64 bytes_before = Stats::t_download_bytes;
                // Apply collected guest writes before downloading GPU data over guest memory.
                InvalidateGPUCache();
                timing.applied = Stats::Now();
                renderer->ReadRasterizer()->FlushRegionForRead(
                    raster_area.start_address, raster_area.end_address - raster_area.start_address);
                timing.host_ns = Stats::t_host_waits.ns - host_before.ns;
                timing.finishes = Stats::t_host_waits.count - host_before.count;
                timing.bytes = Stats::t_download_bytes - bytes_before;
                timing.end = Stats::Now();
            });
            if (fence == 0) {
                return {};
            }
            // The split's back runs it after the entry it is on. The tick sent through the GPU
            // thread's queue still runs it without the split.
            VideoCommon::GpuSplit::Get().RequestTick();
            gpu_thread.TickGPU(is_async);
            if (traced) [[unlikely]] {
                // While the GPU thread runs the flush.
                renderer->ReadRasterizer()->TraceRead(trace, ReadTrace::Step::Calibrate);
            }
            if (!WaitForSyncOperation(fence)) {
                return {};
            }
        } else if (traced) [[unlikely]] {
            renderer->ReadRasterizer()->TraceRead(trace, ReadTrace::Step::Calibrate);
        }
        // The GPU thread submitted the downloads without waiting for the host GPU: this thread
        // waits for them and writes them to guest memory, while the GPU thread goes on.
        const u64 finish_start = Stats::Now();
        if (traced) [[unlikely]] {
            ReadTrace::t_read = &trace;
        }
        renderer->ReadRasterizer()->FinishRead(raster_area.start_address,
                                               raster_area.end_address - raster_area.start_address);
        const u64 woke = Stats::Now();
        if (traced) [[unlikely]] {
            ReadTrace::t_read = nullptr;
            trace.landed = woke;
            renderer->ReadRasterizer()->TraceRead(trace, ReadTrace::Step::Done);
        }
        timing.finish_ns = woke - finish_start;
        timing.in_flight = raster_area.in_flight;
        Stats::RecordReactive(raster_area, core, request, timing, woke);
        return raster_area;
    }

    /// Notify rasterizer that any caches of the specified region should be invalidated
    void InvalidateRegion(DAddr addr, u64 size, bool preserve_gpu_writes) {
        if (preserve_gpu_writes) {
            VideoCore::RasterizerInterface* rasterizer = renderer->ReadRasterizer();
            if (!rasterizer->TryCacheInvalidation(addr, size)) {
                const u64 request = VideoCommon::GpuWaitStats::Now();
                const u64 fence = RequestSyncOperation([rasterizer, addr, size] {
                    rasterizer->FlushRegion(addr, size, VideoCommon::CacheType::BufferCache);
                    rasterizer->OnCacheInvalidation(addr, size);
                });
                if (fence == 0) {
                    return;
                }
                gpu_thread.TickGPU(is_async);
                (void)WaitForSyncOperation(fence);
                VideoCommon::GpuWaitStats::RecordSync(VideoCommon::GpuWaitStats::Site::Invalidate,
                                                      VideoCommon::GpuWaitStats::Now() - request);
            }
            return;
        }
        gpu_thread.InvalidateRegion(addr, size);
    }

    bool OnCPUWrite(DAddr addr, u64 size) {
        return renderer->ReadRasterizer()->OnCPUWrite(addr, size);
    }

    /// Notify rasterizer that any caches of the specified region should be flushed and invalidated
    void FlushAndInvalidateRegion(DAddr addr, u64 size) {
        gpu_thread.FlushAndInvalidateRegion(addr, size, is_async);
    }

    void RequestComposite(std::vector<Tegra::FramebufferConfig>&& layers, std::vector<Service::Nvidia::NvFence>&& fences,
                          std::function<void()> on_composited) {
        if (sync_request_failed.load(std::memory_order_acquire)) {
            return;
        }
        const size_t num_fences{fences.size()};
        size_t current_request_counter{};
        if (num_fences != 0) {
            std::unique_lock<std::mutex> lk(request_swap_mutex);
            if (free_swap_counters.empty()) {
                current_request_counter = request_swap_counters.size();
                request_swap_counters.emplace_back(num_fences);
            } else {
                current_request_counter = free_swap_counters.front();
                request_swap_counters[current_request_counter] = num_fences;
                free_swap_counters.pop_front();
            }
        }
        pending_composite_fence = RequestSyncOperation(
            [this, current_request_counter, num_fences, composite_layers = std::move(layers),
             composite_fences = std::move(fences), done = std::move(on_composited)] {
                if (num_fences == 0) {
                    CompositeOnOwner(composite_layers, done);
                    return;
                }
                auto& syncpoint_manager = system.Host1x().GetSyncpointManager();
                const auto executer = [this, current_request_counter, composite_layers, done]() {
                    {
                        std::unique_lock<std::mutex> lk(request_swap_mutex);
                        if (--request_swap_counters[current_request_counter] != 0) {
                            return;
                        }
                        free_swap_counters.push_back(current_request_counter);
                    }
                    CompositeOnOwner(composite_layers, done);
                };
                for (size_t i = 0; i < num_fences; i++) {
                    syncpoint_manager.RegisterGuestAction(composite_fences[i].id,
                                                          composite_fences[i].value, executer);
                }
            });
        if (pending_composite_fence != 0) {
            gpu_thread.TickGPU(is_async);
        }
    }

    /// A present whose fences were all reached, on the thread that reached the last one. Every
    /// present goes through due_composites, so none overtakes one queued for the owner.
    void CompositeOnOwner(const VideoCommon::DueComposites::Layers& layers,
                          std::function<void()> done) {
        if (sync_request_failed.load(std::memory_order_acquire)) {
            return;
        }
        const auto composite = [this](const VideoCommon::DueComposites::Layers& due) {
            renderer->Composite(due);
        };
        // A fence another thread reached waits for the owner's next tick. That thread may be one
        // the GPU threads wait for, so it doesn't wait.
        due_composites.Reached(
            layers, VideoCommon::GpuSplit::OwnsScheduler(), composite, [this, composite] {
                if (RequestSyncOperation([this, composite] { due_composites.Run(composite); }) !=
                    0) {
                    gpu_thread.TickGPU(true);
                }
            },
            std::move(done));
    }

    bool WaitForComposite() {
        const u64 fence = pending_composite_fence;
        if (fence == 0) {
            return !sync_request_failed.load(std::memory_order_acquire);
        }
        pending_composite_fence = 0;
        if (shutting_down.load(std::memory_order_relaxed)) {
            return !sync_request_failed.load(std::memory_order_acquire);
        }
        return WaitForSyncOperation(fence);
    }

    std::vector<u8> GetAppletCaptureBuffer() {
        std::vector<u8> out;

        const auto wait_fence =
            RequestSyncOperation([&] { out = renderer->GetAppletCaptureBuffer(); });
        if (wait_fence == 0) {
            return {};
        }
        gpu_thread.TickGPU(is_async);
        if (!WaitForSyncOperation(wait_fence)) {
            return {};
        }

        return out;
    }

    Core::System& system;

    const bool use_nvdec;

    s32 new_channel_id{1};
    /// Shader build notifier
    VideoCore::ShaderNotify shader_notify;
    /// When true, we are about to shut down emulation session, so terminate outstanding tasks
    std::atomic_bool shutting_down{};

    std::array<std::atomic<u32>, Service::Nvidia::MaxSyncPoints> syncpoints{};

    std::array<std::list<u32>, Service::Nvidia::MaxSyncPoints> syncpt_interrupts;

    std::mutex sync_mutex;
    std::mutex device_mutex;

    std::condition_variable sync_cv;

    std::list<std::function<void()>> sync_requests;
    std::atomic<u64> current_sync_fence{};
    std::atomic<AmpereAnchor> ampere_anchor{};
    mutable std::atomic<AmpereTimestamps> title_timestamps{AmpereTimestamps::Unknown};
    u64 last_sync_fence{}; ///< The last request's fence (written under the mutex)
    std::atomic<u64> requested_sync_fence{}; ///< last_sync_fence, for TickWork without the mutex

    VideoCommon::PendingMaps pending_maps;
    std::mutex sync_request_mutex;
    std::condition_variable sync_request_cv;
    /// The GPU threads stopped and the requests were dropped (NotifyShutdown, under the mutex).
    std::atomic<bool> sync_requests_dropped{};
    std::atomic_bool sync_request_failed{};

    /// InvalidateGPUCache: the writes it gathered and is applying, on each thread doing so.
    std::vector<const std::vector<std::pair<DAddr, u64>>*> applying_writes;
    std::mutex applying_writes_mutex;

    const bool is_async;

    std::unique_ptr<Core::Frontend::GraphicsContext> cpu_context;

    Tegra::Control::Scheduler scheduler;
    std::mutex channel_mutex;
    ::Common::unordered_map<s32, std::shared_ptr<Tegra::Control::ChannelState>> channels;
    std::vector<std::shared_ptr<Control::ChannelState>> retired_channels;
    Tegra::Control::ChannelState* current_channel{};
    s32 bound_channel{-1};
    s32 closed_bound_channel{-1};

    std::deque<size_t> free_swap_counters;
    std::deque<size_t> request_swap_counters;
    std::mutex request_swap_mutex;
    VideoCommon::DueComposites due_composites;
    u64 pending_composite_fence{};

    // Destroy the GPU thread, then the renderer, while their channel state is still alive.
    std::unique_ptr<VideoCore::RendererBase> renderer;
    VideoCommon::GPUThread::ThreadManager gpu_thread;
};

GPU::GPU(Core::System& system, bool is_async, bool use_nvdec)
    : impl{std::make_unique<Impl>(system, is_async, use_nvdec)}
{}

GPU::~GPU() = default;

std::shared_ptr<Control::ChannelState> GPU::AllocateChannel() {
    return impl->AllocateChannel();
}

std::vector<std::shared_ptr<Control::ChannelState>> GPU::Channels() const {
    std::vector<std::shared_ptr<Control::ChannelState>> channels;
    {
        std::scoped_lock lock{impl->channel_mutex};
        for (const auto& [id, channel] : impl->channels) {
            channels.push_back(channel);
        }
    }
    std::ranges::sort(channels, {}, [](const auto& channel) { return channel->bind_id; });
    return channels;
}

void GPU::InitChannel(Control::ChannelState& to_init, u64 program_id) {
    impl->InitChannel(to_init, program_id);
}

void GPU::BindChannel(s32 channel_id) {
    impl->BindChannel(channel_id);
}

void GPU::ReleaseChannel(Control::ChannelState& to_release) {
    impl->ReleaseChannel(to_release);
}

void GPU::ReleaseDispatchedChannel(s32 channel) {
    impl->ReleaseDispatchedChannel(channel);
}

void GPU::InitAddressSpace(Tegra::MemoryManager& memory_manager) {
    impl->InitAddressSpace(memory_manager);
}

void GPU::BindRenderer(std::unique_ptr<VideoCore::RendererBase> renderer) {
    impl->BindRenderer(std::move(renderer));
}

void GPU::FlushCommands() {
    impl->FlushCommands();
}

void GPU::InvalidateGPUCache() {
    impl->InvalidateGPUCache();
}

bool GPU::HasPendingCPUWrites(DAddr addr, u64 size) {
    for (auto& manager : impl->system.GetGPUDirtyMemoryManager()) {
        if (manager.Overlaps(addr, size)) {
            return true;
        }
    }
    return false;
}

void GPU::ForEachPendingCpuWrite(const std::function<void(DAddr, size_t)>& callback) {
    impl->ForEachPendingCpuWrite(callback);
}

void GPU::OnCommandListEnd() {
    impl->OnCommandListEnd();
}

u64 GPU::RequestFlush(DAddr addr, std::size_t size) {
    return impl->RequestSyncOperation([this, addr, size]() {
        impl->renderer->ReadRasterizer()->FlushRegion(addr, size);
    });
}

u64 GPU::RunOnGpuThread(std::function<void()>&& action) {
    return impl->RequestSyncOperation(std::move(action));
}

u64 GPU::CurrentSyncRequestFence() const {
    return impl->CurrentSyncRequestFence();
}

bool GPU::WaitForSyncOperation(u64 fence) {
    return impl->WaitForSyncOperation(fence);
}

void GPU::TickWork() {
    impl->TickWork();
}

bool GPU::HasSyncRequestFailed() const {
    return impl->sync_request_failed.load(std::memory_order_acquire);
}

/// Gets a mutable reference to the Host1x interface
Host1x::Host1x& GPU::Host1x() {
    return impl->system.Host1x();
}

/// Gets an immutable reference to the Host1x interface.
const Host1x::Host1x& GPU::Host1x() const {
    return impl->system.Host1x();
}

Engines::Maxwell3D& GPU::Maxwell3D() {
    return impl->current_channel->payload->maxwell_3d;
}

const Engines::Maxwell3D& GPU::Maxwell3D() const {
    return impl->current_channel->payload->maxwell_3d;
}

Engines::KeplerCompute& GPU::KeplerCompute() {
    return impl->current_channel->payload->kepler_compute;
}

const Engines::KeplerCompute& GPU::KeplerCompute() const {
    return impl->current_channel->payload->kepler_compute;
}

Tegra::DmaPusher& GPU::DmaPusher() {
    return impl->current_channel->payload->dma_pusher;
}

const Tegra::DmaPusher& GPU::DmaPusher() const {
    return impl->current_channel->payload->dma_pusher;
}

VideoCore::RendererBase& GPU::Renderer() {
    return *impl->renderer;
}

const VideoCore::RendererBase& GPU::Renderer() const {
    return *impl->renderer;
}

VideoCore::ShaderNotify& GPU::ShaderNotify() {
    return impl->shader_notify;
}

const VideoCore::ShaderNotify& GPU::ShaderNotify() const {
    return impl->shader_notify;
}

void GPU::RequestComposite(std::vector<Tegra::FramebufferConfig>&& layers,
                           std::vector<Service::Nvidia::NvFence>&& fences,
                           std::function<void()> on_composited) {
    impl->RequestComposite(std::move(layers), std::move(fences), std::move(on_composited));
}

bool GPU::WaitForComposite() {
    return impl->WaitForComposite();
}

std::vector<u8> GPU::GetAppletCaptureBuffer() {
    return impl->GetAppletCaptureBuffer();
}

u64 GPU::GetTicks() const {
    return impl->GetTicks();
}

bool GPU::IsAsync() const {
    return impl->is_async;
}

bool GPU::HasSuspendedChannels() const {
    return impl->scheduler.HasPendingChannelsAnyThread();
}

bool GPU::UseNvdec() const {
    return impl->use_nvdec;
}

void GPU::RendererFrameEndNotify() {
    impl->RendererFrameEndNotify();
}

void GPU::Start() {
    impl->Start();
}

void GPU::NotifyShutdown() {
    impl->NotifyShutdown();
}

bool GPU::WaitForIdle() {
    return impl->WaitForIdle();
}

void GPU::ObtainContext() {
    impl->ObtainContext();
}

void GPU::ReleaseContext() {
    impl->ReleaseContext();
}

void GPU::PushGPUEntries(s32 channel, Tegra::CommandList&& entries) {
    impl->PushGPUEntries(channel, std::move(entries));
}

VideoCore::RasterizerDownloadArea GPU::OnCPURead(PAddr addr, u64 size) {
    return impl->OnCPURead(addr, size);
}

void GPU::FlushRegion(DAddr addr, u64 size) {
    impl->FlushRegion(addr, size);
}

void GPU::RunInOrder(std::function<void()>&& func) {
    impl->RunInOrder(std::move(func));
}

void GPU::MapInOrder(GPUVAddr gpu_addr, u64 size, std::function<void()>&& func) {
    impl->MapInOrder(gpu_addr, size, std::move(func));
}

bool GPU::IsMapPending(GPUVAddr gpu_addr, u64 size) const {
    return impl->IsMapPending(gpu_addr, size);
}

void GPU::InvalidateRegion(DAddr addr, u64 size, bool preserve_gpu_writes) {
    impl->InvalidateRegion(addr, size, preserve_gpu_writes);
}

bool GPU::OnCPUWrite(DAddr addr, u64 size) {
    return impl->OnCPUWrite(addr, size);
}

void GPU::FlushAndInvalidateRegion(DAddr addr, u64 size) {
    impl->FlushAndInvalidateRegion(addr, size);
}

} // namespace Tegra

namespace VideoCore {

bool MayHoldGpuWrites(DAddr addr, u64 size) {
    return !Tegra::g_nx2_ampere.load(std::memory_order_relaxed) ||
           Tegra::Nx2MayBeGpuWritten(addr, size);
}

} // namespace VideoCore
