/********************************************************************************
 * Copyright (c) 2026 Contributors to the Eclipse Foundation
 *
 * See the NOTICE file(s) distributed with this work for additional
 * information regarding copyright ownership.
 *
 * This program and the accompanying materials are made available under the
 * terms of the Apache License Version 2.0 which is available at
 * https://www.apache.org/licenses/LICENSE-2.0
 *
 * SPDX-License-Identifier: Apache-2.0
 ********************************************************************************/
#include <gtest/gtest.h>
#include <unistd.h>
#include <signal.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <thread>

#include "tests/integration/watchdog/common/heartbeat.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/report_running.h>

using score::mw::lifecycle::test::HeartbeatReader;

namespace
{

/// @brief Main loop cycle time of the Launch Manager (kMainLoopCycleTimeMs, see known limitations).
/// The heartbeat is incremented at least once per cycle.
constexpr std::chrono::milliseconds kMainLoopCycle{50};

/// @brief Time to observe the heartbeat. Long enough for several increments of a running Launch Manager.
constexpr auto kObservationTime = 10 * kMainLoopCycle;

/// @brief SIGSTOP is delivered asynchronously. A main loop iteration that is already running when kill() returns can
/// still increment the heartbeat, so the frozen value is only taken after this settle time.
constexpr auto kStopSettleTime = 4 * kMainLoopCycle;

/// @brief Resumes the Launch Manager when leaving the scope, so that a failed expectation does not leave it stopped.
class ResumeOnExit
{
  public:
    explicit ResumeOnExit(pid_t pid) noexcept : pid_{pid}
    {
    }
    ~ResumeOnExit()
    {
        static_cast<void>(kill(pid_, SIGCONT));
    }
    ResumeOnExit(const ResumeOnExit&) = delete;
    ResumeOnExit& operator=(const ResumeOnExit&) = delete;
    ResumeOnExit(ResumeOnExit&&) = delete;
    ResumeOnExit& operator=(ResumeOnExit&&) = delete;

  private:
    pid_t pid_;
};

}  // namespace

// While the Launch Manager runs, it increments the heartbeat counter of the default watchdog every main loop
// iteration. When the Launch Manager stops executing, the heartbeat must stop increasing, so that an external monitor
// can detect it.
//
// The Launch Manager is frozen with SIGSTOP and resumed with SIGCONT. Both are plain POSIX signals and work on all
// targets without a debugger. This process is a child of the Launch Manager and keeps running while it is stopped.
// It does not interact with the Launch Manager while it is stopped.
TEST(WatchdogHeartbeatCounter, StopsIncreasingWhileLaunchManagerIsFrozen)
{
    const pid_t launch_manager = getppid();
    std::unique_ptr<HeartbeatReader> heartbeat;

    TEST_STEP("Open heartbeat shared memory")
    {
        heartbeat = HeartbeatReader::open();
        ASSERT_NE(heartbeat, nullptr) << "Failed to open the heartbeat shared memory region";
    }

    TEST_STEP("Heartbeat increases while the Launch Manager is running")
    {
        const std::uint64_t before = heartbeat->read();
        std::this_thread::sleep_for(kObservationTime);
        EXPECT_GT(heartbeat->read(), before);
    }

    std::uint64_t frozen{};
    {
        ResumeOnExit resume{launch_manager};

        TEST_STEP("Freeze the Launch Manager")
        {
            ASSERT_EQ(kill(launch_manager, SIGSTOP), 0);
            std::this_thread::sleep_for(kStopSettleTime);
            frozen = heartbeat->read();
        }

        TEST_STEP("Heartbeat does not increase while the Launch Manager is frozen")
        {
            std::this_thread::sleep_for(kObservationTime);
            EXPECT_EQ(heartbeat->read(), frozen);
        }

        TEST_STEP("Resume the Launch Manager")
        {
            ASSERT_EQ(kill(launch_manager, SIGCONT), 0);
        }
    }

    TEST_STEP("Heartbeat increases again after the Launch Manager is resumed")
    {
        std::this_thread::sleep_for(kObservationTime);
        EXPECT_GT(heartbeat->read(), frozen);
    }
}

int main()
{
    score::mw::lifecycle::report_running();

    TestRunner::Init();
    const auto result = TestRunner::RunTests();
    TestRunner::EndTest();
    TestRunner::WaitForTermination();
    return result;
}
