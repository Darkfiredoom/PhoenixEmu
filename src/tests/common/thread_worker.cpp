// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <atomic>
#include <chrono>

#include <catch2/catch_test_macros.hpp>

#include "common/thread_worker.h"

TEST_CASE("ThreadWorker waits no longer than its limit", "[common][thread_worker]") {
    std::atomic_bool blocked{true};
    Common::ThreadWorker workers{1, "LimitTest"};
    workers.QueueWork([&] { blocked.wait(true); });
    CHECK_FALSE(workers.WaitForRequestsFor(std::chrono::milliseconds{20}));
    blocked = false;
    blocked.notify_one();
    CHECK(workers.WaitForRequestsFor(std::chrono::seconds{30}));
}
