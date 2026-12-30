// SPDX-FileCopyrightText: 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <list>
#include <mutex>
#include <stop_token>

#include "common/common_types.h"
#include "common/logging.h"

namespace Tegra {

namespace Host1x {

class SyncpointManager {
public:
    static constexpr size_t NUM_MAX_SYNCPOINTS = 192;

    u32 GetGuestSyncpointValue(u32 id) const {
        if (id >= NUM_MAX_SYNCPOINTS) {
            return 0;
        }
        return syncpoints_guest[id].load(std::memory_order_acquire);
    }

    u32 GetHostSyncpointValue(u32 id) const {
        if (id >= NUM_MAX_SYNCPOINTS) {
            return 0;
        }
        return syncpoints_host[id].load(std::memory_order_acquire);
    }

    struct RegisteredAction {
        explicit RegisteredAction(u32 expected_value_, u64 id_, std::function<void()>&& action_)
            : expected_value{expected_value_}, id{id_}, action{std::move(action_)} {}
        u32 expected_value;
        u64 id;
        std::function<void()> action;
    };
    using ActionHandle = u64;

    template <typename Func>
    ActionHandle RegisterGuestAction(u32 syncpoint_id, u32 expected_value, Func&& action) {
        if (syncpoint_id >= NUM_MAX_SYNCPOINTS) {
            // An id outside the table can never be reached: run the action at once, as when the
            // value was already met, so a caller waiting on it is not left hanging.
            LOG_ERROR(HW_GPU, "Ignoring guest action on invalid syncpoint {:#x}", syncpoint_id);
            action();
            return {};
        }
        return RegisterAction(syncpoints_guest[syncpoint_id], guest_action_storage[syncpoint_id],
                              expected_value, std::move(action));
    }

    template <typename Func>
    ActionHandle RegisterHostAction(u32 syncpoint_id, u32 expected_value, Func&& action) {
        if (syncpoint_id >= NUM_MAX_SYNCPOINTS) {
            LOG_ERROR(HW_GPU, "Ignoring host action on invalid syncpoint {:#x}", syncpoint_id);
            action();
            return {};
        }
        return RegisterAction(syncpoints_host[syncpoint_id], host_action_storage[syncpoint_id],
                              expected_value, std::move(action));
    }

    void DeregisterGuestAction(u32 syncpoint_id, const ActionHandle& handle);

    void DeregisterHostAction(u32 syncpoint_id, const ActionHandle& handle);

    void IncrementGuest(u32 syncpoint_id);

    void IncrementHost(u32 syncpoint_id);

    void WaitGuest(u32 syncpoint_id, u32 expected_value);

    void WaitHost(u32 syncpoint_id, u32 expected_value);

    /// Wait up to timeout until syncpoint reaches expected_value: true if reached.
    bool WaitHostFor(u32 syncpoint_id, u32 expected_value, std::chrono::milliseconds timeout);

    bool WaitHostFor(u32 syncpoint_id, u32 expected_value, std::chrono::milliseconds timeout,
                     const std::stop_token& stop_token);

    /// As WaitHost, until the value is reached or stop_token is stopped: true if it was reached.
    bool WaitHost(u32 syncpoint_id, u32 expected_value, const std::stop_token& stop_token);

    bool IsReadyGuest(u32 syncpoint_id, u32 expected_value) const {
        if (syncpoint_id >= NUM_MAX_SYNCPOINTS) {
            // Matches the callers that guard with `id < NUM_MAX_SYNCPOINTS` and proceed.
            return true;
        }
        return syncpoints_guest[syncpoint_id].load(std::memory_order_acquire) >= expected_value;
    }

    bool IsReadyHost(u32 syncpoint_id, u32 expected_value) const {
        if (syncpoint_id >= NUM_MAX_SYNCPOINTS) {
            return true;
        }
        return syncpoints_host[syncpoint_id].load(std::memory_order_acquire) >= expected_value;
    }

private:
    void Increment(std::atomic<u32>& syncpoint, std::condition_variable& wait_cv,
                   std::list<RegisteredAction>& action_storage);

    ActionHandle RegisterAction(std::atomic<u32>& syncpoint,
                                std::list<RegisteredAction>& action_storage, u32 expected_value,
                                std::function<void()>&& action);

    void DeregisterAction(std::list<RegisteredAction>& action_storage, const ActionHandle& handle);

    void Wait(std::atomic<u32>& syncpoint, std::condition_variable& wait_cv, u32 expected_value);

    std::array<std::atomic<u32>, NUM_MAX_SYNCPOINTS> syncpoints_guest{};
    std::array<std::atomic<u32>, NUM_MAX_SYNCPOINTS> syncpoints_host{};

    std::array<std::list<RegisteredAction>, NUM_MAX_SYNCPOINTS> guest_action_storage;
    std::array<std::list<RegisteredAction>, NUM_MAX_SYNCPOINTS> host_action_storage;

    std::mutex guard;
    u64 last_action_id{};
    std::condition_variable wait_guest_cv;
    std::condition_variable wait_host_cv;
};

} // namespace Host1x

} // namespace Tegra
