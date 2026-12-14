// *******************************************************************************
// Copyright (c) 2026 Contributors to the Eclipse Foundation
//
// See the NOTICE file(s) distributed with this work for additional
// information regarding copyright ownership.
//
// This program and the accompanying materials are made available under the
// terms of the Apache License Version 2.0 which is available at
// https://www.apache.org/licenses/LICENSE-2.0
//
// SPDX-License-Identifier: Apache-2.0
// *******************************************************************************
#ifndef SCORE_HEALTH_MONITOR_INTERNAL_CONFIGURATION_FILE_H
#define SCORE_HEALTH_MONITOR_INTERNAL_CONFIGURATION_FILE_H

#include "score/health_monitor/src/cpp/internal/health_monitor_config.h"
#include "score/result/result.h"

#include <array>
#include <cstdint>
#include <string_view>

namespace score::health_monitor::details
{

/// @brief Configuration file that `HealthMonitorBuilder::Load()` reads, relative to the working directory.
const std::string_view kDefaultConfigurationFile{"./etc/hmon_config.json"};

/// @brief `schema_version` that the parser supports.
constexpr std::uint32_t kSupportedSchemaVersion{1U};

/// @brief Schema default of `supervisor_api_cycle_ms`.
/// It equals the builder default.
constexpr std::uint32_t kDefaultSupervisorApiCycleMs{500U};

/// @brief Schema default of `internal_processing_cycle_ms`.
/// It equals the builder default.
constexpr std::uint32_t kDefaultInternalProcessingCycleMs{100U};

// Keys of each object of the schema `score/health_monitor/configuration/health_monitor_config_schema.json`.
// Every key of an object is required, except in the root object and in `thread_parameters`.

/// @brief Keys of the root object.
const std::array<std::string_view, 7U> kRootKeys{
    {"schema_version",
     "supervisor_api_cycle_ms",
     "internal_processing_cycle_ms",
     "thread_parameters",
     "deadline_monitors",
     "heartbeat_monitors",
     "logic_monitors"}};

/// @brief Required keys of the root object.
const std::array<std::string_view, 1U> kRootRequiredKeys{{"schema_version"}};

/// @brief Keys of `thread_parameters`.
/// None is required.
const std::array<std::string_view, 3U> kThreadParametersKeys{{"scheduler_parameters", "affinity", "stack_size"}};

/// @brief Keys of `scheduler_parameters`.
const std::array<std::string_view, 2U> kSchedulerParametersKeys{{"policy", "priority"}};

/// @brief Values of `policy`.
/// The index is the `SchedulerPolicy` value.
const std::array<std::string_view, 3U> kSchedulingPolicies{{"OTHER", "FIFO", "RR"}};

/// @brief Keys of a deadline monitor.
const std::array<std::string_view, 2U> kDeadlineMonitorKeys{{"tag", "deadlines"}};

/// @brief Keys of a deadline.
const std::array<std::string_view, 2U> kDeadlineKeys{{"tag", "range"}};

/// @brief Keys of a heartbeat monitor.
const std::array<std::string_view, 2U> kHeartbeatMonitorKeys{{"tag", "range"}};

/// @brief Keys of a logic monitor.
const std::array<std::string_view, 3U> kLogicMonitorKeys{{"tag", "initial_state", "states"}};

/// @brief Keys of a logic monitor state.
const std::array<std::string_view, 2U> kStateKeys{{"tag", "allowed_states"}};

/// @brief Keys of a time range.
const std::array<std::string_view, 2U> kTimeRangeKeys{{"min_ms", "max_ms"}};

/// @brief Parses `json` into a configuration.
/// The configuration owns its tags, so `json` need not outlive the call.
/// @return The configuration, or one of these errors:
/// `ErrorCode::kUnsupportedConfigurationVersion` if `schema_version` is not `kSupportedSchemaVersion`.
/// `ErrorCode::kInvalidConfiguration` if `json` is not valid JSON, breaks the schema, or has `min_ms` above `max_ms`.
/// @note `HealthMonitorImpl::Create()` checks the rules that the schema only describes, e.g. unique tags.
/// @note An allocation failure terminates the process.
score::Result<HealthMonitorConfig> ParseConfiguration(const std::string_view json) noexcept;

/// @brief Parses the JSON configuration file `file_name` into a configuration.
/// @return The configuration, an error of `ParseConfiguration()`, or one of these errors:
/// `ErrorCode::kConfigFileNotFound` if no file exists at `file_name`, also if a directory of the path is a file.
/// `ErrorCode::kConfigFilePermissionDenied` if the process may not read the file.
/// `ErrorCode::kInvalidConfiguration` if `file_name` is not a regular file, e.g. a directory, a FIFO or a device.
/// `ErrorCode::kInvalidConfiguration` also if the file is larger than `score::json::JsonParser::kMaxFileSize`,
/// or cannot be read for another reason.
/// @note A FIFO at `file_name` does not block the call.
/// @note An allocation failure terminates the process.
score::Result<HealthMonitorConfig> LoadConfigurationFile(const std::string_view file_name) noexcept;

}  // namespace score::health_monitor::details

#endif  // SCORE_HEALTH_MONITOR_INTERNAL_CONFIGURATION_FILE_H
