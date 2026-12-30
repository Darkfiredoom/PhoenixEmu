// SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "common/logging.h"
#include "video_core/host1x/syncpoint_manager.h"

namespace Tegra {

namespace Host1x {

SyncpointManager::ActionHandle SyncpointManager::RegisterAction(
    std::atomic<u32>& syncpoint, std::list<RegisteredAction>& action_storage, u32 expected_value,
    std::function<void()>&& action) {
    if (syncpoint.load(std::memory_order_acquire) >= expected_value) {
        action();
        return {};
    }

    std::scoped_lock lk(guard);
    if (syncpoint.load(std::memory_order_relaxed) >= expected_value) {
        action();
        return {};
    }
    auto it = action_storage.begin();
    while (it != action_storage.end()) {
        if (it->expected_value >= expected_value) {
            break;
        }
        ++it;
    }
    return action_storage.emplace(it, expected_value, ++last_action_id, std::move(action))->id;
}

void SyncpointManager::DeregisterAction(std::list<RegisteredAction>& action_storage,
                                        const ActionHandle& handle) {
    if (handle == 0) {
        return;
    }
    std::scoped_lock lk(guard);

    for (auto it = action_storage.begin(); it != action_storage.end(); it++) {
        if (it->id == handle) {
            action_storage.erase(it);
            return;
        }
    }
}

void SyncpointManager::DeregisterGuestAction(u32 syncpoint_id, const ActionHandle& handle) {
    if (syncpoint_id >= NUM_MAX_SYNCPOINTS) {
        return;
    }
    DeregisterAction(guest_action_storage[syncpoint_id], handle);
}

void SyncpointManager::DeregisterHostAction(u32 syncpoint_id, const ActionHandle& handle) {
    if (syncpoint_id >= NUM_MAX_SYNCPOINTS) {
        return;
    }
    DeregisterAction(host_action_storage[syncpoint_id], handle);
}

void SyncpointManager::IncrementGuest(u32 syncpoint_id) {
    if (syncpoint_id >= NUM_MAX_SYNCPOINTS) {
        LOG_ERROR(HW_GPU, "Ignoring increment of invalid syncpoint {:#x}", syncpoint_id);
        return;
    }
    Increment(syncpoints_guest[syncpoint_id], wait_guest_cv, guest_action_storage[syncpoint_id]);
}

void SyncpointManager::IncrementHost(u32 syncpoint_id) {
    if (syncpoint_id >= NUM_MAX_SYNCPOINTS) {
        return;
    }
    Increment(syncpoints_host[syncpoint_id], wait_host_cv, host_action_storage[syncpoint_id]);
}

void SyncpointManager::WaitGuest(u32 syncpoint_id, u32 expected_value) {
    if (syncpoint_id >= NUM_MAX_SYNCPOINTS) {
        // An id outside the table can never be reached: nothing to wait on.
        return;
    }
    Wait(syncpoints_guest[syncpoint_id], wait_guest_cv, expected_value);
}

void SyncpointManager::WaitHost(u32 syncpoint_id, u32 expected_value) {
    if (syncpoint_id >= NUM_MAX_SYNCPOINTS) {
        return;
    }
    Wait(syncpoints_host[syncpoint_id], wait_host_cv, expected_value);
}

bool SyncpointManager::WaitHostFor(u32 syncpoint_id, u32 expected_value,
                                   std::chrono::milliseconds timeout) {
    if (syncpoint_id >= NUM_MAX_SYNCPOINTS) {
        return true;
    }
    const auto& syncpoint = syncpoints_host[syncpoint_id];
    const auto reached = [&] { return syncpoint.load(std::memory_order_acquire) >= expected_value; };
    if (reached()) {
        return true;
    }
    std::unique_lock lk(guard);
    return wait_host_cv.wait_for(lk, timeout, reached);
}

bool SyncpointManager::WaitHostFor(u32 syncpoint_id, u32 expected_value,
                                   std::chrono::milliseconds timeout,
                                   const std::stop_token& stop_token) {
    if (syncpoint_id >= NUM_MAX_SYNCPOINTS) {
        return true;
    }
    const auto& syncpoint = syncpoints_host[syncpoint_id];
    const auto reached = [&] { return syncpoint.load(std::memory_order_acquire) >= expected_value; };
    if (reached()) {
        return true;
    }
    if (stop_token.stop_requested()) {
        return false;
    }
    const std::stop_callback wake{stop_token, [this] {
        std::scoped_lock lk(guard);
        wait_host_cv.notify_all();
    }};
    std::unique_lock lk(guard);
    wait_host_cv.wait_for(lk, timeout, [&] { return reached() || stop_token.stop_requested(); });
    return reached();
}

void SyncpointManager::Increment(std::atomic<u32>& syncpoint, std::condition_variable& wait_cv,
                                 std::list<RegisteredAction>& action_storage) {
    auto new_value{syncpoint.fetch_add(1, std::memory_order_acq_rel) + 1};

    std::scoped_lock lk(guard);
    auto it = action_storage.begin();
    while (it != action_storage.end()) {
        if (it->expected_value > new_value) {
            break;
        }
        it->action();
        it = action_storage.erase(it);
    }
    wait_cv.notify_all();
}

bool SyncpointManager::WaitHost(u32 syncpoint_id, u32 expected_value,
                                const std::stop_token& stop_token) {
    if (syncpoint_id >= NUM_MAX_SYNCPOINTS) {
        return true;
    }
    std::atomic<u32>& syncpoint = syncpoints_host[syncpoint_id];
    const auto reached = [&] {
        return syncpoint.load(std::memory_order_acquire) >= expected_value;
    };
    if (reached()) {
        return true;
    }
    // The callback notifies under guard, so a stop requested between the waiter's look at the
    // token and its sleep still wakes it. Made before guard is taken: it runs at once when the
    // stop was already requested.
    const std::stop_callback wake{stop_token, [this] {
        std::scoped_lock lk(guard);
        wait_host_cv.notify_all();
    }};
    std::unique_lock lk(guard);
    wait_host_cv.wait(lk, [&] { return reached() || stop_token.stop_requested(); });
    return reached();
}

void SyncpointManager::Wait(std::atomic<u32>& syncpoint, std::condition_variable& wait_cv,
                            u32 expected_value) {
    const auto pred = [&]() { return syncpoint.load(std::memory_order_acquire) >= expected_value; };
    if (pred()) {
        return;
    }

    std::unique_lock lk(guard);
    wait_cv.wait(lk, pred);
}

} // namespace Host1x

} // namespace Tegra
