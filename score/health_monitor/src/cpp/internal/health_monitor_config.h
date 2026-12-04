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

#ifndef SCORE_HEALTH_MONITOR_INTERNAL_HEALTH_MONITOR_CONFIG_H
#define SCORE_HEALTH_MONITOR_INTERNAL_HEALTH_MONITOR_CONFIG_H

#include "score/health_monitor/tag.h"
#include "score/health_monitor/thread_parameters.h"
#include "score/health_monitor/time_range.h"

#include <chrono>
#include <vector>

namespace score::health_monitor::details
{

/// @brief One deadline of a deadline monitor.
struct DeadlineConfig
{
    DeadlineTag tag;
    /// @brief Time within which the deadline must stop after it starts.
    TimeRange range;
};

/// @brief One state of a logic monitor and the states it can move to.
struct StateNodeConfig
{
    StateTag state;
    /// @brief Targets of the transitions from `state`.
    std::vector<StateTag> allowed_states;
};

/// @brief Tag and deadlines of one deadline monitor.
struct DeadlineMonitorConfig
{
    MonitorTag tag;
    std::vector<DeadlineConfig> deadlines;
};

/// @brief Tag and time range of one heartbeat monitor.
struct HeartbeatMonitorConfig
{
    MonitorTag tag;
    /// @brief Allowed time between two heartbeats.
    TimeRange range;
};

/// @brief Tag and state graph of one logic monitor.
struct LogicMonitorConfig
{
    MonitorTag tag;
    /// @brief State before the first transition.
    StateTag initial_state;
    std::vector<StateNodeConfig> states;
};

/// @brief Configuration of the health monitor and all its monitors.
/// @note It owns the text of every tag, with the text allocated by `std::allocator`.
struct HealthMonitorConfig
{
    std::vector<DeadlineMonitorConfig> deadline_monitors;
    std::vector<HeartbeatMonitorConfig> heartbeat_monitors;
    std::vector<LogicMonitorConfig> logic_monitors;
    /// @brief Time between two alive notifications to the supervisor.
    std::chrono::milliseconds supervisor_api_cycle{500};
    /// @brief Time between two checks of all monitors.
    std::chrono::milliseconds internal_processing_cycle{100};
    /// @brief Scheduling, CPU affinity and stack size of the worker thread.
    ThreadParameters thread_parameters;
};

}  // namespace score::health_monitor::details

#endif  // SCORE_HEALTH_MONITOR_INTERNAL_HEALTH_MONITOR_CONFIG_H
