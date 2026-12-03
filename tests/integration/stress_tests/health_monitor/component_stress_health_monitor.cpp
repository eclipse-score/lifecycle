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
#include <array>
#include <chrono>
#include <cstddef>
#include <thread>
#include <utility>
#include <vector>

#include "score/health_monitor/health_monitor.h"
#include "score/health_monitor/health_monitor_builder.h"
#include "score/health_monitor/heartbeat_monitor.h"
#include "score/health_monitor/heartbeat_monitor_builder.h"
#include "score/health_monitor/tag.h"
#include "score/health_monitor/taken.h"
#include "score/health_monitor/time_range.h"
#include "score/mw/lifecycle/report_running.h"
#include "tests/utils/test_helper/test_runner.hpp"

namespace
{

using namespace score::health_monitor;
using namespace std::chrono_literals;

constexpr std::size_t kNumMonitors = 1024U;
constexpr std::size_t kNumThreads = 16U;

/// Monitor tags have the fixed form "hb_monitor_NNNN", because a tag keeps a pointer to a const character array
/// and takes its length from the size of the array.
constexpr char kTagPrefix[] = "hb_monitor_";
constexpr std::size_t kTagDigits = 4U;
constexpr std::size_t kTagSize = sizeof(kTagPrefix) - 1U + kTagDigits + 1U;

struct TagText
{
    char text[kTagSize];
};

/// Every monitor expects a heartbeat 50 ms to 500 ms after the previous one and gets one every 150 ms,
/// which leaves room for scheduling delays while the process is under load.
constexpr std::chrono::milliseconds kHeartbeatPeriod{150ms};
constexpr std::chrono::milliseconds kHeartbeatRangeMin{50ms};
constexpr std::chrono::milliseconds kHeartbeatRangeMax{500ms};

/// Must be shorter than two times kHeartbeatRangeMin.
constexpr std::chrono::milliseconds kInternalProcessingCycle{50ms};
constexpr std::chrono::milliseconds kSupervisorApiCycle{50ms};

/// How long the heartbeats are sent. Afterwards they stop and the health monitor has to detect it.
constexpr std::chrono::milliseconds kLoadDuration{10s};

constexpr std::array<TagText, kNumMonitors> MakeTags()
{
    std::array<TagText, kNumMonitors> tags{};
    for (std::size_t index = 0U; index < kNumMonitors; ++index)
    {
        TagText& tag = tags[index];
        for (std::size_t position = 0U; position < (sizeof(kTagPrefix) - 1U); ++position)
        {
            tag.text[position] = kTagPrefix[position];
        }
        std::size_t number = index;
        for (std::size_t digit = 0U; digit < kTagDigits; ++digit)
        {
            tag.text[kTagSize - 2U - digit] = static_cast<char>('0' + static_cast<int>(number % 10U));
            number /= 10U;
        }
        tag.text[kTagSize - 1U] = '\0';
    }
    return tags;
}

/// The tag texts are constant and live for the whole program, as MonitorTag requires.
constexpr std::array<TagText, kNumMonitors> kTags = MakeTags();

}  // namespace

TEST(StressHealthMonitor, ManyHeartbeatMonitors)
{
    HealthMonitorBuilder builder{};
    TEST_STEP("Add heartbeat monitors")
    {
        for (std::size_t index = 0U; index < kNumMonitors; ++index)
        {
            builder = std::move(builder).AddHeartbeatMonitor(
                MonitorTag{kTags[index].text},
                HeartbeatMonitorBuilder{TimeRange{kHeartbeatRangeMin, kHeartbeatRangeMax}});
        }
    }

    auto hm_result = std::move(builder)
                         .WithInternalProcessingCycle(kInternalProcessingCycle)
                         .WithSupervisorApiCycle(kSupervisorApiCycle)
                         .Build();
    ASSERT_TRUE(hm_result.has_value()) << "Failed to build HealthMonitor with " << kNumMonitors << " monitors";
    const auto hm = std::move(hm_result).value();

    std::vector<Taken<HeartbeatMonitor>> monitors;
    monitors.reserve(kNumMonitors);
    TEST_STEP("Get heartbeat monitors")
    {
        for (std::size_t index = 0U; index < kNumMonitors; ++index)
        {
            auto monitor_result = hm->GetHeartbeatMonitor(MonitorTag{kTags[index].text});
            ASSERT_TRUE(monitor_result.has_value()) << "Failed to get heartbeat monitor " << index;
            monitors.push_back(std::move(monitor_result).value());
        }
    }

    ASSERT_TRUE(hm->Start().has_value()) << "Failed to start HealthMonitor";

    TEST_STEP("Report running")
    {
        score::mw::lifecycle::report_running();
    }

    // The health monitor withholds the alive notifications if any monitor misses a heartbeat, which makes the
    // Launch Manager execute the recovery action. The control client test driver verifies that this happens only
    // after the heartbeats stopped.
    TEST_STEP("Send heartbeats from all threads for 10 seconds")
    {
        const auto load_end = std::chrono::steady_clock::now() + kLoadDuration;
        std::vector<std::thread> threads;
        threads.reserve(kNumThreads);
        for (std::size_t thread_index = 0U; thread_index < kNumThreads; ++thread_index)
        {
            threads.emplace_back([&monitors, thread_index, load_end]() {
                while (!TestRunner::g_exit_requested && (std::chrono::steady_clock::now() < load_end))
                {
                    // Sleeping before each round keeps every gap between two heartbeats at least kHeartbeatPeriod.
                    std::this_thread::sleep_for(kHeartbeatPeriod);
                    for (std::size_t index = thread_index; index < monitors.size(); index += kNumThreads)
                    {
                        monitors[index]->Heartbeat();
                    }
                }
            });
        }
        for (auto& thread : threads)
        {
            thread.join();
        }
        EXPECT_FALSE(TestRunner::g_exit_requested) << "Process should not be terminated yet";
    }
}

int main()
{
    TestRunner::Init();
    const auto result = TestRunner::RunTests();
    // The missing heartbeats make the Launch Manager kill this process (verified by the control client test driver).
    TestRunner::WaitForTermination();
    return result;
}
