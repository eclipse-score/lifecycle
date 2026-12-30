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

#include "score/health_monitor/deadline.h"
#include "score/health_monitor/deadline_monitor.h"
#include "score/health_monitor/heartbeat_monitor.h"
#include "score/health_monitor/logic_monitor.h"
#include "score/health_monitor/src/cpp/internal/health_monitor_impl.h"
#include "score/health_monitor/src/cpp/internal/test_helpers.h"
#include "score/os/time.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <memory>
#include <utility>

namespace score::health_monitor::details
{
namespace
{

using namespace std::chrono_literals;
using Nanoseconds = std::chrono::duration<double, std::nano>;

const MonitorTag kHeartbeatMonitor{"heartbeat"};
const MonitorTag kDeadlineMonitor{"deadline monitor"};
const DeadlineTag kDeadline{"deadline"};
const MonitorTag kLogicMonitor{"logic monitor"};
const StateTag kStateA{"state a"};
const StateTag kStateB{"state b"};

constexpr std::size_t kCallsPerWindow{100'000U};
constexpr std::size_t kWindows{5U};
constexpr std::size_t kAgingCalls{1'000'000U};
// Wide enough for noise on loaded CI machines, small enough to catch a duration that grows with the calls.
constexpr double kMaxSlowdown{3.0};

/// @brief Supervisor client that does nothing.
class NoopSupervisorClient final : public SupervisorClient
{
  public:
    NoopSupervisorClient() noexcept = default;

    score::Result<void> Connect() noexcept override
    {
        return {};
    }

    void NotifyAlive() noexcept override
    {
    }
};

/// @brief Average duration of one call, from the fastest of several windows, so a preempted window does not count.
template <typename Operation>
Nanoseconds FastestAverage(Operation& operation)
{
    Nanoseconds fastest{Nanoseconds::max()};
    for (std::size_t window{0U}; window < kWindows; ++window)
    {
        const auto begin = std::chrono::steady_clock::now();
        for (std::size_t call{0U}; call < kCallsPerWindow; ++call)
        {
            operation();
        }
        const Nanoseconds elapsed{std::chrono::steady_clock::now() - begin};
        fastest = std::min(fastest, elapsed / static_cast<double>(kCallsPerWindow));
    }
    return fastest;
}

template <typename Operation>
void Repeat(Operation& operation, const std::size_t calls)
{
    for (std::size_t call{0U}; call < calls; ++call)
    {
        operation();
    }
}

std::unique_ptr<HealthMonitorImpl> CreateHealthMonitor(HealthMonitorConfig config)
{
    config.internal_processing_cycle = 5ms;
    config.supervisor_api_cycle = 5ms;
    auto created = HealthMonitorImpl::Create(
        std::move(config), std::make_unique<NoopSupervisorClient>(), score::os::Time::instance());
    return created.has_value() ? std::move(created).value() : nullptr;
}

TEST(BoundedApiTest, HeartbeatDurationDoesNotGrowWithCalls)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__bounded_api");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description", "Check that the average duration of a heartbeat does not grow after a million heartbeats.");

    // Given: a health monitor with one heartbeat monitor.
    HealthMonitorConfig config;
    config.heartbeat_monitors.push_back(
        HeartbeatMonitorConfig{MonitorTag{kHeartbeatMonitor.View()}, TimeRange{10ms, 5000ms}});
    const auto health_monitor = CreateHealthMonitor(std::move(config));
    ASSERT_NE(health_monitor, nullptr);
    auto heartbeat_monitor = health_monitor->GetHeartbeatMonitor(kHeartbeatMonitor);
    ASSERT_TRUE(heartbeat_monitor.has_value());
    auto heartbeat = [&heartbeat_monitor] {
        heartbeat_monitor.value()->Heartbeat();
    };

    // When: measure, report a million heartbeats, measure again.
    const Nanoseconds first{FastestAverage(heartbeat)};
    Repeat(heartbeat, kAgingCalls);
    const Nanoseconds later{FastestAverage(heartbeat)};

    // Then: a heartbeat is not slower after many heartbeats.
    EXPECT_LT(later.count(), kMaxSlowdown * first.count())
        << "first: " << first.count() << " ns, later: " << later.count() << " ns";
}

TEST(BoundedApiTest, DeadlineStartStopDurationDoesNotGrowWithCalls)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__bounded_api");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description",
        "Check that the average duration of a deadline start and stop does not grow after a million starts and stops.");

    // Given: a health monitor with one deadline whose range allows an immediate stop.
    HealthMonitorConfig config;
    config.deadline_monitors.push_back(DeadlineMonitorConfig{MonitorTag{kDeadlineMonitor.View()}, {}});
    config.deadline_monitors.back().deadlines.push_back(
        DeadlineConfig{DeadlineTag{kDeadline.View()}, TimeRange{0ms, 5000ms}});
    const auto health_monitor = CreateHealthMonitor(std::move(config));
    ASSERT_NE(health_monitor, nullptr);
    auto deadline_monitor = health_monitor->GetDeadlineMonitor(kDeadlineMonitor);
    ASSERT_TRUE(deadline_monitor.has_value());
    auto deadline = deadline_monitor.value()->GetDeadline(kDeadline);
    ASSERT_TRUE(deadline.has_value());
    // The handle stops the deadline when it goes out of scope.
    auto start_stop = [&deadline] {
        const auto handle = deadline.value()->Start();
    };

    // When: measure, start and stop a million times, measure again.
    const Nanoseconds first{FastestAverage(start_stop)};
    Repeat(start_stop, kAgingCalls);
    const Nanoseconds later{FastestAverage(start_stop)};

    // Then: the deadline did not fail, so every call took the normal path, and it is not slower after many calls.
    EXPECT_TRUE(deadline.value()->Start().has_value());
    EXPECT_LT(later.count(), kMaxSlowdown * first.count())
        << "first: " << first.count() << " ns, later: " << later.count() << " ns";
}

TEST(BoundedApiTest, TransitionDurationDoesNotGrowWithCalls)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__bounded_api");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description",
        "Check that the average duration of a state transition does not grow after a million state transitions.");

    // Given: a health monitor with one logic monitor that can move from state a to state b and back.
    HealthMonitorConfig config;
    config.logic_monitors.push_back(TwoStateLogicConfig(kLogicMonitor, kStateA, kStateB));
    const auto health_monitor = CreateHealthMonitor(std::move(config));
    ASSERT_NE(health_monitor, nullptr);
    auto logic_monitor = health_monitor->GetLogicMonitor(kLogicMonitor);
    ASSERT_TRUE(logic_monitor.has_value());
    auto transition = [&logic_monitor, in_state_a = true]() mutable {
        static_cast<void>(logic_monitor.value()->Transition(in_state_a ? kStateB : kStateA));
        in_state_a = !in_state_a;
    };

    // When: measure, make a million transitions, measure again.
    const Nanoseconds first{FastestAverage(transition)};
    Repeat(transition, kAgingCalls);
    const Nanoseconds later{FastestAverage(transition)};

    // Then: every transition was valid, so every call took the normal path, and it is not slower after many calls.
    EXPECT_TRUE(logic_monitor.value()->State().has_value());
    EXPECT_LT(later.count(), kMaxSlowdown * first.count())
        << "first: " << first.count() << " ns, later: " << later.count() << " ns";
}

}  // namespace
}  // namespace score::health_monitor::details
