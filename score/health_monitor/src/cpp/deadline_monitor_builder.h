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

#ifndef SCORE_HEALTH_MONITOR_DEADLINE_MONITOR_BUILDER_H
#define SCORE_HEALTH_MONITOR_DEADLINE_MONITOR_BUILDER_H

#include "score/health_monitor/src/cpp/internal/health_monitor_config.h"
#include "score/health_monitor/tag.h"
#include "score/health_monitor/time_range.h"

#include <vector>

namespace score::health_monitor
{

/// @brief Configuration of one deadline monitor, given to `HealthMonitorBuilder::AddDeadlineMonitor()`.
/// @note The builder keeps a copy of each tag.
/// An allocation failure terminates the process.
class DeadlineMonitorBuilder final
{
  public:
    /// @brief Adds a deadline that must stop within `range` after it starts.
    /// @note A second deadline with the same tag makes `HealthMonitorBuilder::Build()` fail.
    /// @note A range maximum above 2^41 - 1 ms (about 69.7 years) makes `HealthMonitorBuilder::Build()` fail.
    /// @note A monitor without deadlines makes `HealthMonitorBuilder::Build()` fail.
    DeadlineMonitorBuilder AddDeadline(const DeadlineTagView tag, const TimeRange& range) && noexcept;

  private:
    friend class HealthMonitorBuilder;

    /// @brief Deadlines of the monitor, one per `AddDeadline()` call.
    std::vector<details::DeadlineConfig> deadlines_;
};

}  // namespace score::health_monitor

#endif  // SCORE_HEALTH_MONITOR_DEADLINE_MONITOR_BUILDER_H
