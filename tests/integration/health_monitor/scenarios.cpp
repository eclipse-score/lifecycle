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

#include "tests/integration/health_monitor/scenarios.h"

#include <score/health_monitor/deadline.h>
#include <score/health_monitor/deadline_monitor.h>
#include <score/health_monitor/deadline_monitor_builder.h>
#include <score/health_monitor/health_monitor.h>
#include <score/health_monitor/health_monitor_builder.h>
#include <score/health_monitor/heartbeat_monitor.h>
#include <score/health_monitor/heartbeat_monitor_builder.h>
#include <score/health_monitor/logic_monitor.h>
#include <score/health_monitor/logic_monitor_builder.h>
#include <score/health_monitor/tag.h>
#include <score/health_monitor/time_range.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <iostream>
#include <thread>
#include <utility>

namespace hm_app
{
namespace
{
// A short cycle, so a stall of the target rarely puts two heartbeats into one check.
constexpr std::chrono::milliseconds kInternalProcessingCycle{10};
constexpr std::chrono::milliseconds kSupervisorApiCycle{50};
}  // namespace

bool RunHeartbeatScenario(const HeartbeatFault fault)
{
    using namespace score::health_monitor;
    using namespace std::chrono_literals;
    using Clock = std::chrono::steady_clock;

    // kHeartbeatPeriod plus a stall of the target of about 1 s stays below kHeartbeatMax.
    constexpr auto kHeartbeatMin = 100ms;
    constexpr auto kHeartbeatMax = 1500ms;
    constexpr auto kHeartbeatPeriod = 200ms;

    constexpr MonitorTagView kHeartbeatMonitorTag{"hm_app_heartbeat"};
    auto health_monitor_result{
        HealthMonitorBuilder{}
            .AddHeartbeatMonitor(
                kHeartbeatMonitorTag, HeartbeatMonitorBuilder{TimeRange::Create(kHeartbeatMin, kHeartbeatMax).value()})
            .WithInternalProcessingCycle(kInternalProcessingCycle)
            .WithSupervisorApiCycle(kSupervisorApiCycle)
            .Build()};
    if (!health_monitor_result.has_value())
    {
        std::cerr << "Couldn't build the Health Monitor: " << health_monitor_result.error() << std::endl;
        return false;
    }
    const auto health_monitor{std::move(health_monitor_result).value()};

    auto monitor_result{health_monitor->GetHeartbeatMonitor(kHeartbeatMonitorTag)};
    if (!monitor_result.has_value())
    {
        std::cerr << "Couldn't get the heartbeat monitor: " << monitor_result.error() << std::endl;
        return false;
    }
    const auto monitor{std::move(monitor_result).value()};

    const auto start_result{health_monitor->Start()};
    if (!start_result.has_value())
    {
        std::cerr << "Couldn't start the Health Monitor: " << start_result.error() << std::endl;
        return false;
    }
    // The range of the first heartbeat starts at Start().
    auto next_heartbeat{Clock::now() + kHeartbeatPeriod};
    if (!ReportRunning())
    {
        return false;
    }

    while (!ExitRequested())
    {
        std::this_thread::sleep_until(next_heartbeat);
        const bool inject_fault{TakeFaultRequest() && (fault != HeartbeatFault::kNone)};

        if (inject_fault && (fault == HeartbeatFault::kMissing))
        {
            std::cout << "hm_app: fault injected: missing" << std::endl;
            // Longer than kHeartbeatMax plus the alive supervision timeout in config.json, so the failure is detected.
            SleepUnlessExitRequested(4000ms);
        }

        monitor->Heartbeat();

        if (inject_fault && (fault == HeartbeatFault::kTooFrequent))
        {
            std::cout << "hm_app: fault injected: too_frequent" << std::endl;
            std::this_thread::sleep_for(20ms);  // Below kHeartbeatMin.
            monitor->Heartbeat();
        }

        next_heartbeat = Clock::now() + kHeartbeatPeriod;
    }
    return ReportExited();
}

bool RunDeadlineScenario(const DeadlineFault fault)
{
    using namespace score::health_monitor;
    using namespace std::chrono_literals;

    // kDeadlineWork plus a stall of the target of about 1 s stays below kDeadlineMax.
    constexpr auto kDeadlineMin = 100ms;
    constexpr auto kDeadlineMax = 1500ms;
    constexpr auto kDeadlineWork = 200ms;

    constexpr MonitorTagView kDeadlineMonitorTag{"hm_app_deadline"};
    constexpr DeadlineTagView kDeadlineTag{"hm_app_work"};
    auto health_monitor_result{HealthMonitorBuilder{}
                                   .AddDeadlineMonitor(
                                       kDeadlineMonitorTag,
                                       DeadlineMonitorBuilder{}.AddDeadline(
                                           kDeadlineTag, TimeRange::Create(kDeadlineMin, kDeadlineMax).value()))
                                   .WithInternalProcessingCycle(kInternalProcessingCycle)
                                   .WithSupervisorApiCycle(kSupervisorApiCycle)
                                   .Build()};
    if (!health_monitor_result.has_value())
    {
        std::cerr << "Couldn't build the Health Monitor: " << health_monitor_result.error() << std::endl;
        return false;
    }
    const auto health_monitor{std::move(health_monitor_result).value()};

    auto monitor_result{health_monitor->GetDeadlineMonitor(kDeadlineMonitorTag)};
    if (!monitor_result.has_value())
    {
        std::cerr << "Couldn't get the deadline monitor: " << monitor_result.error() << std::endl;
        return false;
    }
    const auto monitor{std::move(monitor_result).value()};

    auto deadline_result{monitor->GetDeadline(kDeadlineTag)};
    if (!deadline_result.has_value())
    {
        std::cerr << "Couldn't get the deadline: " << deadline_result.error() << std::endl;
        return false;
    }
    const auto deadline{std::move(deadline_result).value()};

    const auto start_result{health_monitor->Start()};
    if (!start_result.has_value())
    {
        std::cerr << "Couldn't start the Health Monitor: " << start_result.error() << std::endl;
        return false;
    }
    if (!ReportRunning())
    {
        return false;
    }

    while (!ExitRequested())
    {
        const bool inject_fault{TakeFaultRequest() && (fault != DeadlineFault::kNone)};

        auto handle_result{deadline->Start()};
        if (!handle_result.has_value())
        {
            // After a failure, keep running until the Launch Manager ends the application.
            std::cout << "hm_app: deadline start failed: " << handle_result.error() << std::endl;
            std::this_thread::sleep_for(kDeadlineWork);
            continue;
        }
        DeadlineHandle handle{std::move(handle_result).value()};

        if (inject_fault && (fault == DeadlineFault::kNotStopped))
        {
            std::cout << "hm_app: fault injected: not_stopped" << std::endl;
            // Leaked on purpose, so the deadline is never stopped.
            static_cast<void>(new DeadlineHandle{std::move(handle)});
            std::this_thread::sleep_for(kDeadlineWork);
            continue;
        }

        auto work{kDeadlineWork};
        if (inject_fault && (fault == DeadlineFault::kTooEarly))
        {
            std::cout << "hm_app: fault injected: too_early" << std::endl;
            work = 0ms;  // Below kDeadlineMin.
        }
        std::this_thread::sleep_for(work);
        handle.Stop();
    }
    return ReportExited();
}

bool RunLogicScenario(const LogicFault fault)
{
    using namespace score::health_monitor;
    using namespace std::chrono_literals;

    constexpr MonitorTagView kLogicMonitorTag{"hm_app_logic"};
    constexpr std::array<StateTagView, 3> kStates{
        {StateTagView{"idle"}, StateTagView{"working"}, StateTagView{"reporting"}}};
    // idle is added last, so a monitor that starts in the first added state fails.
    auto health_monitor_result{HealthMonitorBuilder{}
                                   .AddLogicMonitor(
                                       kLogicMonitorTag,
                                       LogicMonitorBuilder{kStates[0]}
                                           .AddState(kStates[1], std::array<StateTagView, 1>{{kStates[2]}})
                                           .AddState(kStates[2], std::array<StateTagView, 1>{{kStates[0]}})
                                           .AddState(kStates[0], std::array<StateTagView, 1>{{kStates[1]}}))
                                   .WithInternalProcessingCycle(kInternalProcessingCycle)
                                   .WithSupervisorApiCycle(kSupervisorApiCycle)
                                   .Build()};
    if (!health_monitor_result.has_value())
    {
        std::cerr << "Couldn't build the Health Monitor: " << health_monitor_result.error() << std::endl;
        return false;
    }
    const auto health_monitor{std::move(health_monitor_result).value()};

    auto monitor_result{health_monitor->GetLogicMonitor(kLogicMonitorTag)};
    if (!monitor_result.has_value())
    {
        std::cerr << "Couldn't get the logic monitor: " << monitor_result.error() << std::endl;
        return false;
    }
    const auto monitor{std::move(monitor_result).value()};

    const auto start_result{health_monitor->Start()};
    if (!start_result.has_value())
    {
        std::cerr << "Couldn't start the Health Monitor: " << start_result.error() << std::endl;
        return false;
    }
    if (!ReportRunning())
    {
        return false;
    }

    std::size_t current{0U};
    bool transitions_reported{true};
    while (!ExitRequested())
    {
        std::this_thread::sleep_for(100ms);
        const bool inject_fault{TakeFaultRequest() && (fault != LogicFault::kNone)};
        if (!transitions_reported)
        {
            continue;
        }

        std::size_t next{(current + 1U) % kStates.size()};
        StateTagView target{kStates[next]};
        if (inject_fault && (fault == LogicFault::kInvalidTransition))
        {
            std::cout << "hm_app: fault injected: invalid_transition" << std::endl;
            next = (current + 2U) % kStates.size();
            target = kStates[next];
        }
        if (inject_fault && (fault == LogicFault::kUnknownState))
        {
            std::cout << "hm_app: fault injected: unknown_state" << std::endl;
            target = StateTagView{"unknown"};
            // Stop the transitions, so only the unknown state can cause the detection.
            transitions_reported = false;
        }

        const auto transition_result{monitor->Transition(target)};
        if (!transition_result.has_value())
        {
            std::cout << "hm_app: transition failed: " << transition_result.error() << std::endl;
            continue;
        }
        current = next;
    }
    return ReportExited();
}

}  // namespace hm_app
