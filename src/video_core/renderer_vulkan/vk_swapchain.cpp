// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <limits>
#include <ranges>
#include <vector>

#ifdef __ANDROID__
#include <android/api-level.h>
#endif

#include "common/display_hdr.h"
#include "common/logging.h"
#include "common/nx2_activity.h"
#include "common/settings.h"
#include "common/settings_enums.h"
#include "common/thread.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_swapchain.h"
#include "video_core/vulkan_common/vk_enum_string_helper.h"
#include "video_core/vulkan_common/vulkan_device.h"
#include "video_core/vulkan_common/vulkan_wrapper.h"
#include "vulkan/vulkan_core.h"

namespace Vulkan {

namespace {

VkSurfaceFormatKHR ChooseSwapSurfaceFormat(vk::Span<VkSurfaceFormatKHR> formats,
                                         VkFormat requested_format,
                                         VkColorSpaceKHR requested_color_space) {
    if (requested_format == VK_FORMAT_R16G16B16A16_SFLOAT ||
        requested_format == VK_FORMAT_A2B10G10R10_UNORM_PACK32 ||
        requested_color_space != VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
        // A swapchain may only use a pair the surface lists
        // (VUID-VkSwapchainCreateInfoKHR-imageFormat-01273).
        const bool listed = std::ranges::any_of(formats, [&](const VkSurfaceFormatKHR& format) {
            return format.format == requested_format &&
                   format.colorSpace == requested_color_space;
        });
        if (listed) {
            return {
                .format = requested_format,
                .colorSpace = requested_color_space,
            };
        }
        LOG_ERROR(Render_Vulkan, "The surface has no {} {} format, presenting SDR",
                  string_VkFormat(requested_format), string_VkColorSpaceKHR(requested_color_space));
    }
    if (formats.size() == 1 && formats[0].format == VK_FORMAT_UNDEFINED) {
        VkSurfaceFormatKHR format;
        format.format = VK_FORMAT_B8G8R8A8_UNORM;
        format.colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        return format;
    }
    const auto& found = std::find_if(formats.begin(), formats.end(), [](const auto& format) {
        return format.format == VK_FORMAT_B8G8R8A8_UNORM &&
               format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    });
    if (found != formats.end()) {
        return *found;
    }
    const auto sdr = std::find_if(formats.begin(), formats.end(), [](const auto& format) {
        return format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    });
    return sdr != formats.end() ? *sdr : formats[0];
}

static VkPresentModeKHR ChooseSwapPresentMode(bool has_imm, bool has_mailbox,
                                              bool has_fifo_relaxed) {
    // Mailbox doesn't lock the application like FIFO (vsync)
    // FIFO present mode locks the framerate to the monitor's refresh rate
    Settings::VSyncMode setting = [has_imm, has_mailbox]() {
        // Choose Mailbox or Immediate if unlocked and those modes are supported
        const auto mode = Settings::values.vsync_mode.GetValue();
        if (Settings::values.frame_gen.GetValue() &&
            Settings::FrameGenTypeInUse() != Settings::FrameGenType::AmdFsr) {
            return mode == Settings::VSyncMode::FifoRelaxed ? mode : Settings::VSyncMode::Fifo;
        }
        if (Settings::values.use_speed_limit.GetValue() &&
            Settings::values.current_speed_mode.GetValue() != Settings::SpeedMode::Turbo) {
            return mode;
        }
        switch (mode) {
        case Settings::VSyncMode::Fifo:
        case Settings::VSyncMode::FifoRelaxed:
            if (has_mailbox) {
                return Settings::VSyncMode::Mailbox;
            } else if (has_imm) {
                return Settings::VSyncMode::Immediate;
            }
            [[fallthrough]];
        default:
            return mode;
        }
    }();
    if (setting == Settings::VSyncMode::Immediate && !has_imm) {
        setting = Settings::VSyncMode::Mailbox;
    }
    if ((setting == Settings::VSyncMode::Mailbox && !has_mailbox) ||
        (setting == Settings::VSyncMode::FifoRelaxed && !has_fifo_relaxed)) {
        setting = Settings::VSyncMode::Fifo;
    }

    switch (setting) {
    case Settings::VSyncMode::Immediate:
        return VK_PRESENT_MODE_IMMEDIATE_KHR;
    case Settings::VSyncMode::Mailbox:
        return VK_PRESENT_MODE_MAILBOX_KHR;
    case Settings::VSyncMode::Fifo:
        return VK_PRESENT_MODE_FIFO_KHR;
    case Settings::VSyncMode::FifoRelaxed:
        return VK_PRESENT_MODE_FIFO_RELAXED_KHR;
    default:
        return VK_PRESENT_MODE_FIFO_KHR;
    }
}

VkExtent2D ChooseSwapExtent(const VkSurfaceCapabilitiesKHR& capabilities, u32 width, u32 height) {
    constexpr auto undefined_size{(std::numeric_limits<u32>::max)()};
    if (capabilities.currentExtent.width != undefined_size) {
        return capabilities.currentExtent;
    }
    VkExtent2D extent;
    extent.width = (std::max)(capabilities.minImageExtent.width,
                            (std::min)(capabilities.maxImageExtent.width, width));
    extent.height = (std::max)(capabilities.minImageExtent.height,
                             (std::min)(capabilities.maxImageExtent.height, height));
    return extent;
}

VkCompositeAlphaFlagBitsKHR ChooseAlphaFlags(const VkSurfaceCapabilitiesKHR& capabilities) {
    if (capabilities.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) {
        return VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    } else if (capabilities.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR) {
        return VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    } else {
        LOG_ERROR(Render_Vulkan, "Unknown composite alpha flags value {:#x}",
                  capabilities.supportedCompositeAlpha);
        return VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    }
}

} // Anonymous namespace

std::optional<VkSurfaceFormatKHR> ChooseHdrSurfaceFormat(
    std::span<const VkSurfaceFormatKHR> formats, Settings::HdrSwapchain preferred) {
    constexpr VkSurfaceFormatKHR hdr10{VK_FORMAT_A2B10G10R10_UNORM_PACK32,
                                       VK_COLOR_SPACE_HDR10_ST2084_EXT};
    constexpr VkSurfaceFormatKHR scrgb{VK_FORMAT_R16G16B16A16_SFLOAT,
                                       VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT};
    const auto listed = [&](const VkSurfaceFormatKHR& wanted) {
        return std::ranges::any_of(formats, [&](const VkSurfaceFormatKHR& format) {
            return format.format == wanted.format && format.colorSpace == wanted.colorSpace;
        });
    };
    const auto& first = preferred == Settings::HdrSwapchain::Scrgb ? scrgb : hdr10;
    const auto& second = preferred == Settings::HdrSwapchain::Scrgb ? hdr10 : scrgb;
    if (listed(first)) {
        return first;
    }
    if (listed(second)) {
        return second;
    }
    return std::nullopt;
}

Swapchain::Swapchain(
    VkSurfaceKHR_T* surface_,
    const Device& device_,
    Scheduler& scheduler_,
    u32 width_,
    u32 height_,
    VkSurfaceFormatKHR requested)
    : surface(surface_)
    , device{device_}
    , scheduler{scheduler_}
{
    if (!Create(surface, width_, height_, requested.format, requested.colorSpace)) {
        LOG_ERROR(Render_Vulkan, "Initial swapchain creation failed: surface has zero extent");
        throw vk::Exception(VK_ERROR_INITIALIZATION_FAILED);
    }
    watchdog = std::jthread([this](std::stop_token token) { WatchWaits(token); });
}

Swapchain::~Swapchain() {
    if (frame_gen_swapchain) {
        AmdFrameGen::WaitForPresents();
        Destroy();
        AmdFrameGen::Shutdown();
    }
    Common::DisplayHdrMonitor::Instance().SetPresentingHdr(false);
}

bool Swapchain::Create(
    VkSurfaceKHR_T* surface_,
    u32 width_,
    u32 height_,
    VkFormat requested_format_,
    VkColorSpaceKHR requested_color_space_)
{
    is_outdated = false;
    // Keep recreation pending until creation succeeds, including zero-extent surfaces.
    is_suboptimal = true;
    width = width_;
    height = height_;
    surface = surface_;
    requested_format = requested_format_;
    requested_color_space = requested_color_space_;

    const auto physical_device = device.GetPhysical();
    const auto capabilities{physical_device.GetSurfaceCapabilitiesKHR(VkSurfaceKHR(surface))};
    if (capabilities.maxImageExtent.width == 0 || capabilities.maxImageExtent.height == 0) {
        return false;
    }

    // AMD's present thread uses its queue until its presents finish; idle that first.
    if (frame_gen_swapchain) {
        AmdFrameGen::WaitForPresents();
    }
    // Submitted work may still wait on the old acquire/present semaphores; destroying them under
    // it loses the device on MoltenVK (window moved to a display with a different scale).
    if (IsCreated()) {
        const WaitScope waiting{*this, "device idle before recreating the swapchain", 0,
                                scheduler.CurrentTick()};
        std::scoped_lock lock{scheduler.submit_mutex};
        const VkResult result = device.GetLogical().WaitIdle();
        if (result == VK_ERROR_DEVICE_LOST) {
            device.ReportLoss();
        }
        vk::Check(result);
    }
    Destroy();

    CreateSwapchain(capabilities);
    CreateSemaphores();
    is_suboptimal = false;

    resource_ticks.clear();
    resource_ticks.resize(image_count);
    return true;
}

bool Swapchain::AcquireNextImage(bool may_flush, u32 game_frame_presents) {
    const auto began = std::chrono::steady_clock::now();
    const VkResult result =
        frame_gen_swapchain
            ? AmdFrameGen::AcquireNextImage(device, frame_gen_swapchain,
                                            *present_semaphores[frame_index], &image_index)
            : device.GetLogical().AcquireNextImageKHR(
                  *swapchain, ACQUIRE_TIMEOUT_NS, *present_semaphores[frame_index],
                  VK_NULL_HANDLE, &image_index);
    Common::Nx2Activity::NoteDisplayWait(Common::Nx2Activity::DisplayWait::Acquire, began);
    switch (ClassifyAcquire(result)) {
    case AcquireAction::Present:
        is_suboptimal |= result == VK_SUBOPTIMAL_KHR;
        break;
    case AcquireAction::Recreate:
        // No image was acquired, so image_index is stale: the caller recreates and tries again.
        // A timeout lands here too: a display that went away can leave the acquire waiting.
        is_outdated = true;
        ReportRecovery(result, "vkAcquireNextImageKHR", std::chrono::steady_clock::now() - began);
        return true;
    case AcquireAction::Throw:
        ReportRecovery(result, "vkAcquireNextImageKHR", std::chrono::steady_clock::now() - began);
        if (result == VK_ERROR_DEVICE_LOST) {
            device.ReportLoss();
        }
        throw vk::Exception(result);
    }

    const WaitScope waiting{*this, "scheduler wait for the image's last use", image_index,
                            resource_ticks[image_index]};

    // The frame pacing target is what reaches the screen (the user's call: "60 FPS" means a
    // steady 60, with frame generation too). The images presented here include the built-in
    // generators' frames, so each counts; AMD's runtime adds one frame after each of ours, so
    // with its swapchain ours are paced at half the target.
    // With AMD's swapchain generating one frame per game frame, the cap counts both, so the game
    // runs at half of it. Menus and loading screens generate nothing: they get the whole cap
    // (60 fps menus with a 60 cap, not 30).
    const double per_frame =
        frame_gen_swapchain != VK_NULL_HANDLE && AmdFrameGen::GeneratingNow() ? 0.5 : 1.0;
    const auto wait_with_frame_pacing = [this, may_flush, per_frame, game_frame_presents] {
    switch (Settings::values.frame_pacing_mode.GetValue()) {
    case Settings::FramePacingMode::Target_Auto:
        scheduler.Wait(resource_ticks[image_index], 0.0, may_flush);
        break;
    case Settings::FramePacingMode::Target_30:
        scheduler.Wait(resource_ticks[image_index], 30.0 * per_frame, may_flush,
                       game_frame_presents);
        break;
    case Settings::FramePacingMode::Target_60:
        scheduler.Wait(resource_ticks[image_index], 60.0 * per_frame, may_flush,
                       game_frame_presents);
        break;
    case Settings::FramePacingMode::Target_90:
        scheduler.Wait(resource_ticks[image_index], 90.0 * per_frame, may_flush,
                       game_frame_presents);
        break;
    case Settings::FramePacingMode::Target_120:
        scheduler.Wait(resource_ticks[image_index], 120.0 * per_frame, may_flush,
                       game_frame_presents);
        break;
    case Settings::FramePacingMode::Steady: {
        // The GPU first, unpaced; the time since the last frame was let go is then this frame's
        // own (the pacing's sleep is not in it), and the pace follows from those times.
        scheduler.Wait(resource_ticks[image_index], 0.0, may_flush);
        const auto now = std::chrono::steady_clock::now();
        if (steady_last_release != std::chrono::steady_clock::time_point{} &&
            steady_pace.AddFrame(
                std::chrono::duration<double, std::milli>(now - steady_last_release).count())) {
            LOG_INFO(Render_Vulkan, "Frame pacing (Steady): {:.0f} fps", steady_pace.TargetFps());
        }
        scheduler.Wait(0, steady_pace.TargetFps() * per_frame, may_flush, game_frame_presents);
        steady_last_release = std::chrono::steady_clock::now();
        break;
    }
    }
    };

#ifdef __ANDROID__
    if (android_get_device_api_level() >= 30) {
        scheduler.Wait(resource_ticks[image_index], 0.0, may_flush);
    } else {
        wait_with_frame_pacing();
    }
#else
    wait_with_frame_pacing();
#endif

    resource_ticks[image_index] = scheduler.CurrentTick();

    // A suboptimal acquire still acquired an image and signals its semaphore: present it, and let
    // NeedsRecreation() recreate at the next frame.
    return false;
}

void Swapchain::Present(VkSemaphore render_semaphore,
                        const AmdFrameGen::PresentTarget& frame_gen) {
    const auto present_queue{device.GetPresentQueue()};
    const VkSwapchainKHR handle = frame_gen_swapchain ? frame_gen_swapchain : *swapchain;
    const VkPresentInfoKHR present_info{
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .pNext = nullptr,
        .waitSemaphoreCount = render_semaphore ? 1U : 0U,
        .pWaitSemaphores = &render_semaphore,
        .swapchainCount = 1,
        .pSwapchains = &handle,
        .pImageIndices = &image_index,
        .pResults = nullptr,
    };
    const WaitScope waiting{*this, "vkQueuePresentKHR", image_index, scheduler.CurrentTick()};
    const Common::Nx2Activity::WorkScope presenting{Common::Nx2Activity::Work::Present};
    // AMD's present submits to the graphics queue itself, taking the submit lock as it does.
    std::unique_lock lock{scheduler.submit_mutex, std::defer_lock};
    if (!frame_gen_swapchain) {
        lock.lock();
    }
    bool accepted = false;
    const auto began = std::chrono::steady_clock::now();
    const VkResult result = frame_gen_swapchain
                                ? AmdFrameGen::Present(*present_queue, present_info, frame_gen)
                                : present_queue.Present(present_info);
    Common::Nx2Activity::NoteDisplayWait(Common::Nx2Activity::DisplayWait::Present, began);
    const PresentResult outcome = ClassifyPresent(result);
    is_outdated |= RecreateAfterPresent(outcome);
    switch (outcome) {
    case PresentResult::Shown:
        if (result == VK_SUBOPTIMAL_KHR) {
            LOG_DEBUG(Render_Vulkan, "Suboptimal swapchain");
        }
        accepted = true;
        Common::Nx2Activity::NoteHostPresent();
        break;
    case PresentResult::OutOfDate:
    case PresentResult::NotQueued:
        ReportRecovery(result, "vkQueuePresentKHR", std::chrono::steady_clock::now() - began);
        break;
    case PresentResult::SurfaceLost:
        // The frame's copy is already submitted, so it is not presented again: the next frame
        // recreates the surface and the swapchain.
        surface_lost = true;
        ReportRecovery(result, "vkQueuePresentKHR", std::chrono::steady_clock::now() - began);
        break;
    case PresentResult::Failed:
        if (result == VK_ERROR_DEVICE_LOST) {
            device.ReportLoss();
        }
        LOG_CRITICAL(Render_Vulkan, "Failed to present with error {}", string_VkResult(result));
        break;
    }
    if (accepted) {
        if (const auto recovered = recovery.Succeed(std::chrono::steady_clock::now())) {
            LOG_WARNING(Render_Vulkan,
                        "Present recovered after {} ms and {} failed attempt(s), first failure {}",
                        recovered->duration.count(), recovered->failures,
                        string_VkResult(recovered->first_result));
        }
    }
    ++frame_index;
    if (frame_index >= image_count) {
        frame_index = 0;
    }
}

void Swapchain::BeginWait(const char* what, u64 index, u64 tick) {
    wait_watch.Begin(what, index, tick, std::chrono::steady_clock::now());
}

void Swapchain::EndWait() {
    if (const auto ended = wait_watch.End(std::chrono::steady_clock::now())) {
        LOG_WARNING(Render_Vulkan, "Present path wait ended: {} took {} ms (image index {}, tick {})",
                    ended->what, ended->elapsed.count(), ended->index, ended->tick);
    }
}

void Swapchain::WatchWaits(std::stop_token token) {
    Common::SetCurrentThreadName("VulkanPresentWatch");
    std::unique_lock lock{watchdog_mutex};
    while (!token.stop_requested()) {
        watchdog_cv.wait_for(lock, token, std::chrono::milliseconds{250}, [] { return false; });
        const auto stalled = wait_watch.Poll(std::chrono::steady_clock::now(), WAIT_STALL_THRESHOLD);
        if (!stalled) {
            continue;
        }
        LOG_WARNING(Render_Vulkan,
                    "Present path wait stalled: {} for over {} ms (image index {}, waiting for "
                    "tick {}, current tick {}, GPU tick {})",
                    stalled->what, stalled->elapsed.count(), stalled->index, stalled->tick,
                    scheduler.CurrentTick(), scheduler.KnownGpuTick());
    }
}

bool Swapchain::SurfaceExtentChanged() const {
    if (!IsCreated()) {
        return false;
    }
    const auto capabilities = device.GetPhysical().GetSurfaceCapabilitiesKHR(VkSurfaceKHR(surface));
    return Vulkan::SurfaceExtentChanged(capabilities.currentExtent, extent);
}

void Swapchain::ReportRecovery(VkResult result, std::string_view what,
                               std::chrono::steady_clock::duration took) {
    if (!recovery.Fail(result, std::chrono::steady_clock::now())) {
        return;
    }
    LOG_WARNING(Render_Vulkan,
                "Present path stalled: {} returned {} after {} ms (swapchain {}x{} {}), "
                "recreating the swapchain",
                what, string_VkResult(result),
                std::chrono::duration_cast<std::chrono::milliseconds>(took).count(), extent.width,
                extent.height, string_VkFormat(surface_format.format));
}

void Swapchain::CreateSwapchain(const VkSurfaceCapabilitiesKHR& capabilities) {
    const auto physical_device{device.GetPhysical()};
    const auto formats{physical_device.GetSurfaceFormatsKHR(VkSurfaceKHR(surface))};
    const auto present_modes = physical_device.GetSurfacePresentModesKHR(VkSurfaceKHR(surface));

    // Keep the SDR choice available even while the active swapchain is HDR.
    sdr_image_format = ChooseSwapSurfaceFormat(formats, VK_FORMAT_B8G8R8A8_UNORM,
                                              VK_COLOR_SPACE_SRGB_NONLINEAR_KHR).format;

    has_mailbox = std::find(present_modes.begin(), present_modes.end(), VK_PRESENT_MODE_MAILBOX_KHR)
                  != present_modes.end();
    has_imm = std::find(present_modes.begin(), present_modes.end(),
                        VK_PRESENT_MODE_IMMEDIATE_KHR) != present_modes.end();
    has_fifo_relaxed = std::find(present_modes.begin(), present_modes.end(),
                                 VK_PRESENT_MODE_FIFO_RELAXED_KHR) != present_modes.end();

    const VkCompositeAlphaFlagBitsKHR alpha_flags{ChooseAlphaFlags(capabilities)};
    surface_format = ChooseSwapSurfaceFormat(formats, requested_format, requested_color_space);
    Common::DisplayHdrMonitor::Instance().SetPresentingHdr(surface_format.colorSpace !=
                                                           VK_COLOR_SPACE_SRGB_NONLINEAR_KHR);
    present_mode = ChooseSwapPresentMode(has_imm, has_mailbox, has_fifo_relaxed);

    u32 requested_image_count{capabilities.minImageCount + 1};
    // Ensure Triple buffering if possible.
    if (capabilities.maxImageCount > 0) {
        if (requested_image_count > capabilities.maxImageCount) {
            requested_image_count = capabilities.maxImageCount;
        } else {
            requested_image_count =
                (std::max)(requested_image_count, (std::min)(3U, capabilities.maxImageCount));
        }
    } else {
        requested_image_count = (std::max)(requested_image_count, 3U);
    }
    VkSwapchainCreateInfoKHR swapchain_ci{
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .pNext = nullptr,
        .flags = 0,
        .surface = VkSurfaceKHR(surface),
        .minImageCount = requested_image_count,
        .imageFormat = surface_format.format,
        .imageColorSpace = surface_format.colorSpace,
        .imageExtent = {},
        .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = nullptr,
#ifdef __ANDROID__
        // On Android, do not allow surface rotation to deviate from the frontend.
        .preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
#else
        .preTransform = capabilities.currentTransform,
#endif
        .compositeAlpha = alpha_flags,
        .presentMode = present_mode,
        .clipped = VK_FALSE,
        .oldSwapchain = VkSwapchainKHR{},
    };
    const u32 graphics_family{device.GetGraphicsFamily()};
    const u32 present_family{device.GetPresentFamily()};
    const std::array<u32, 2> queue_indices{graphics_family, present_family};
    if (graphics_family != present_family) {
        swapchain_ci.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        swapchain_ci.queueFamilyIndexCount = static_cast<u32>(queue_indices.size());
        swapchain_ci.pQueueFamilyIndices = queue_indices.data();
    }
    const auto swapchain_view_formats = [](VkFormat format) -> std::array<VkFormat, 2> {
        switch (format) {
        case VK_FORMAT_R8G8B8A8_UNORM:
            return {format, VK_FORMAT_R8G8B8A8_SRGB};
        case VK_FORMAT_R8G8B8A8_SRGB:
            return {format, VK_FORMAT_R8G8B8A8_UNORM};
        case VK_FORMAT_B8G8R8A8_UNORM:
            return {format, VK_FORMAT_B8G8R8A8_SRGB};
        case VK_FORMAT_B8G8R8A8_SRGB:
            return {format, VK_FORMAT_B8G8R8A8_UNORM};
        default:
            return {format, VK_FORMAT_UNDEFINED};
        }
    };
    const auto view_formats = swapchain_view_formats(swapchain_ci.imageFormat);
    VkImageFormatListCreateInfo format_list{
        .sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO_KHR,
        .pNext = nullptr,
        .viewFormatCount = static_cast<u32>(view_formats.size()),
        .pViewFormats = view_formats.data(),
    };
    if (view_formats[1] != VK_FORMAT_UNDEFINED && device.IsKhrSwapchainMutableFormatEnabled() &&
        surface_format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
        format_list.pNext = std::exchange(swapchain_ci.pNext, &format_list);
        swapchain_ci.flags |= VK_SWAPCHAIN_CREATE_MUTABLE_FORMAT_BIT_KHR;
    }
    // Request the size again to reduce the possibility of a TOCTOU race condition.
    const auto updated_capabilities = physical_device.GetSurfaceCapabilitiesKHR(VkSurfaceKHR(surface));
    swapchain_ci.imageExtent = ChooseSwapExtent(updated_capabilities, width, height);
    // The window starts as a tiny placeholder; AMD's swapchain waits for the real size. After a
    // few failures at real sizes the session keeps normal swapchains.
    const bool real_size =
        swapchain_ci.imageExtent.width >= 320 && swapchain_ci.imageExtent.height >= 240;
    if (AmdFrameGen::Requested() && real_size && frame_gen_failures < 3) {
        // AMD's swapchain takes a plain create info: no format list, no mutable format.
        VkSwapchainCreateInfoKHR frame_gen_ci = swapchain_ci;
        frame_gen_ci.pNext = nullptr;
        frame_gen_ci.flags &= ~VK_SWAPCHAIN_CREATE_MUTABLE_FORMAT_BIT_KHR;
        frame_gen_swapchain =
            AmdFrameGen::CreateSwapchain(device, scheduler.submit_mutex, frame_gen_ci);
        if (frame_gen_swapchain == VK_NULL_HANDLE) {
            ++frame_gen_failures;
        }
    }
    if (frame_gen_swapchain) {
        images = AmdFrameGen::GetImages(device, frame_gen_swapchain);
        if (images.empty()) {
            LOG_WARNING(Render_Vulkan,
                        "AMD frame generation: its swapchain returned no images, using a normal "
                        "swapchain");
            AmdFrameGen::FallBackToBuiltIn("its swapchain returned no images");
            AmdFrameGen::DestroySwapchain(device, frame_gen_swapchain);
            AmdFrameGen::Shutdown();
            frame_gen_swapchain = VK_NULL_HANDLE;
            ++frame_gen_failures;
        }
    }
    if (!frame_gen_swapchain) {
        // Don't add code within this and the swapchain creation.
        swapchain = device.GetLogical().CreateSwapchainKHR(swapchain_ci);
        images = swapchain.GetImages();
    }

    extent = swapchain_ci.imageExtent;

    image_count = static_cast<u32>(images.size());
#ifdef __ANDROID__
    // Android is already ordered the same as Switch.
    image_view_format = VK_FORMAT_R8G8B8A8_UNORM;
#else
    image_view_format = VK_FORMAT_B8G8R8A8_UNORM;
#endif
    if (surface_format.colorSpace != VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
        image_view_format = surface_format.format;
    }
}

void Swapchain::CreateSemaphores() {
    present_semaphores.resize(image_count);
    std::ranges::generate(present_semaphores,
                          [this] { return device.GetLogical().CreateSemaphore(); });
    render_semaphores.resize(image_count);
    std::ranges::generate(render_semaphores,
                          [this] { return device.GetLogical().CreateSemaphore(); });
}

void Swapchain::Destroy() {
    frame_index = 0;
    present_semaphores.clear();
    render_semaphores.clear();
    swapchain.reset();
    if (frame_gen_swapchain) {
        AmdFrameGen::DestroySwapchain(device, frame_gen_swapchain);
        frame_gen_swapchain = VK_NULL_HANDLE;
    }
}

void Swapchain::SetHdrMetadata(u16 peak_luminance, u16 reference_white) const {
    if (!device.IsExtHdrMetadataEnabled() ||
        surface_format.colorSpace != VK_COLOR_SPACE_HDR10_ST2084_EXT) {
        return;
    }
    // The game tone maps to the peak it was told about, so that is the brightest the stream
    // gets. Mastering primaries are BT.2020 with a D65 white (the colour space's own); the frame
    // average is not known.
    const VkHdrMetadataEXT metadata{
        .sType = VK_STRUCTURE_TYPE_HDR_METADATA_EXT,
        .pNext = nullptr,
        .displayPrimaryRed = {0.708f, 0.292f},
        .displayPrimaryGreen = {0.170f, 0.797f},
        .displayPrimaryBlue = {0.131f, 0.046f},
        .whitePoint = {0.3127f, 0.3290f},
        .maxLuminance = static_cast<float>(peak_luminance),
        .minLuminance = 0.0f,
        .maxContentLightLevel = static_cast<float>(peak_luminance),
        .maxFrameAverageLightLevel = 0.0f,
    };
    device.GetLogical().SetHdrMetadataEXT(*swapchain, metadata);
    LOG_INFO(Render_Vulkan, "HDR10 metadata: peak {} nits (reference white {} nits)",
             peak_luminance, reference_white);
}

bool Swapchain::NeedsPresentModeUpdate() const {
    const auto requested_mode = ChooseSwapPresentMode(has_imm, has_mailbox, has_fifo_relaxed);
    return present_mode != requested_mode;
}

} // namespace Vulkan
