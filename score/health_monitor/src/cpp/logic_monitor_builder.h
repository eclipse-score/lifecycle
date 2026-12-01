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

#ifndef SCORE_HEALTH_MONITOR_LOGIC_MONITOR_BUILDER_H
#define SCORE_HEALTH_MONITOR_LOGIC_MONITOR_BUILDER_H

#include "score/health_monitor/tag.h"

#include <score/span.hpp>

#include <vector>

namespace score::health_monitor
{

/// @brief State graph of one logic monitor, given to `HealthMonitorBuilder::AddLogicMonitor()`.
/// @pre The text of each tag outlives the call to `HealthMonitorBuilder::Build()`.
class LogicMonitorBuilder final
{
  public:
    /// @brief Creates a state graph that starts in `initial_state`.
    /// @note `HealthMonitorBuilder::Build()` rejects an initial state that no `AddState()` call adds.
    explicit LogicMonitorBuilder(const StateTagView initial_state) noexcept;

    /// @brief Adds `state` and the states it can move to.
    /// @param allowed_states Targets of the transitions from `state`. The builder keeps a copy of the list.
    /// A state can move to itself only if this list contains it.
    /// @note `HealthMonitorBuilder::Build()` rejects a second call with the same `state`,
    /// and a target that no `AddState()` call adds.
    LogicMonitorBuilder AddState(
        const StateTagView state,
        const score::cpp::span<const StateTagView> allowed_states) && noexcept;

  private:
    friend class HealthMonitorBuilder;

    /// @brief One state and its transition targets.
    struct Node
    {
        StateTagView state;
        std::vector<StateTagView> allowed_states;
    };

    /// @brief State before the first transition.
    StateTagView initial_state_;
    /// @brief States of the graph in the order of the `AddState()` calls.
    std::vector<Node> states_;
};

}  // namespace score::health_monitor

#endif  // SCORE_HEALTH_MONITOR_LOGIC_MONITOR_BUILDER_H
