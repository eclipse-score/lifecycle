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

#ifndef SCORE_HEALTH_MONITOR_HEALTH_MONITOR_BUILDER_H
#define SCORE_HEALTH_MONITOR_HEALTH_MONITOR_BUILDER_H

#include "score/health_monitor/deadline_monitor_builder.h"
#include "score/health_monitor/health_monitor.h"
#include "score/health_monitor/heartbeat_monitor_builder.h"
#include "score/health_monitor/logic_monitor_builder.h"
#include "score/health_monitor/src/cpp/internal/health_monitor_config.h"
#include "score/health_monitor/tag.h"
#include "score/health_monitor/thread_parameters.h"
#include "score/result/result.h"

#include <chrono>
#include <memory>
#include <string_view>

namespace score::health_monitor
{

/// @brief Collects the monitor configuration and creates the health monitor.
/// @note The builder keeps a copy of each tag.
/// An allocation failure terminates the process.
/// @note Each monitor needs its own tag, also across the deadline, heartbeat and logic kinds.
class HealthMonitorBuilder final
{
  public:
    /// @brief Creates the health monitor from the file `./etc/hmon_config.json` in the working directory.
    /// @return The health monitor, or one of the errors of `Load(std::string_view)`.
    static score::Result<std::unique_ptr<HealthMonitor>> Load() noexcept;

    /// @brief Creates the health monitor from the JSON configuration file `file_name`.
    /// The file follows the schema `score/health_monitor/configuration/health_monitor_config_schema.json`.
    /// A key that the file does not set takes the default of the builder.
    /// @param file_name Path of the file, absolute or relative to the working directory.
    /// @return The health monitor, an error of `Build()`, or one of these errors:
    /// `ErrorCode::kConfigFileNotFound` if no file exists at `file_name`, also if a directory of the path is a file.
    /// `ErrorCode::kConfigFilePermissionDenied` if the process may not read the file.
    /// `ErrorCode::kUnsupportedConfigurationVersion` if `schema_version` is not supported.
    /// `ErrorCode::kInvalidConfiguration` if the file is not valid JSON, breaks the schema, or cannot be read.
    /// `ErrorCode::kInvalidConfiguration` also if a range has `min_ms` above `max_ms`.
    /// `ErrorCode::kInvalidConfiguration` also if a bound of a range is above `std::chrono::milliseconds::max()`.
    /// `ErrorCode::kInvalidConfiguration` also if `file_name` is not a regular file, e.g. a FIFO or a device.
    /// `ErrorCode::kInvalidConfiguration` also if the file is larger than 64 MiB.
    /// `ErrorCode::kInvalidConfiguration` also if `file_name` does not end in `.json`.
    /// @note A FIFO at `file_name` does not block the call.
    static score::Result<std::unique_ptr<HealthMonitor>> Load(const std::string_view file_name) noexcept;

    /// @brief Adds a deadline monitor under `tag`.
    HealthMonitorBuilder AddDeadlineMonitor(const MonitorTagView tag, DeadlineMonitorBuilder&& monitor) && noexcept;

    /// @brief Adds a heartbeat monitor under `tag`.
    HealthMonitorBuilder AddHeartbeatMonitor(const MonitorTagView tag, HeartbeatMonitorBuilder&& monitor) && noexcept;

    /// @brief Adds a logic monitor under `tag`.
    HealthMonitorBuilder AddLogicMonitor(const MonitorTagView tag, LogicMonitorBuilder&& monitor) && noexcept;

    /// @brief Sets the time between two alive notifications to the supervisor.
    /// @param cycle A positive multiple of the internal processing cycle.
    /// It must not exceed `std::chrono::steady_clock::duration::max()`.
    HealthMonitorBuilder WithSupervisorApiCycle(const std::chrono::milliseconds cycle) && noexcept;

    /// @brief Sets the time between two checks of all monitors.
    /// @param cycle Must be positive and must not exceed `std::chrono::steady_clock::duration::max()`.
    HealthMonitorBuilder WithInternalProcessingCycle(const std::chrono::milliseconds cycle) && noexcept;

    /// @brief Sets the scheduling, CPU affinity and stack size of the worker thread.
    HealthMonitorBuilder WithThreadParameters(ThreadParameters&& thread_parameters) && noexcept;

    /// @brief Creates the health monitor with all its monitors.
    /// @return The health monitor, or one of these errors:
    /// `ErrorCode::kNoMonitors` if no monitor was added.
    /// `ErrorCode::kInvalidArgument` if a tag repeats or a deadline monitor has no deadline.
    /// `ErrorCode::kInvalidArgument` also if a cycle, range, state graph or thread parameter is not valid.
    /// The setter or builder of each input states its rule.
    score::Result<std::unique_ptr<HealthMonitor>> Build() && noexcept;

  private:
    /// @brief Configuration collected so far, with the monitors of each kind in the order of their `Add` calls.
    details::HealthMonitorConfig config_;
};

}  // namespace score::health_monitor

#endif  // SCORE_HEALTH_MONITOR_HEALTH_MONITOR_BUILDER_H
