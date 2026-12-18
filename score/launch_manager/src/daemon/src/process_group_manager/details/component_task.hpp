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

#ifndef SCORE_LCM_COMPONENT_TASK_HPP_INCLUDED
#define SCORE_LCM_COMPONENT_TASK_HPP_INCLUDED

#include "score/mw/launch_manager/process_group_manager/details/local_recovery_action/ilocal_recovery_action.hpp"
#include "score/mw/launch_manager/process_group_manager/icomponent.hpp"
#include <score/stop_token.hpp>
#include <cstdint>
#include <functional>
#include <memory>

namespace score::mw::lifecycle::internal
{

/// @brief Kind of work a ComponentTask performs on its component.
enum class ComponentTaskType : std::uint_least8_t
{
    /// @brief This task is to start activation of the component
    kActivate = 0U,
    /// @brief This task is to deactivate the component
    kDeactivate = 1U,
    /// @brief This task is to execute the recovery action of a failed component
    kRecover = 2U,
};

/// @brief Work to perform on a component that can be sent to the job queue to be executed in parallel.
struct [[nodiscard]] ComponentTask
{
    /// @brief What kind of work to do
    ComponentTaskType type;

    /// @brief The component to be acted upon
    std::reference_wrapper<IComponent> component;

    /// @brief Token to exit and abandon the task early
    score::cpp::stop_token stop_token;

    /// @brief The recovery action to execute, for ComponentTaskType::kRecover
    std::shared_ptr<const ILocalRecoveryAction> recovery_action{};
};

}  // namespace score::mw::lifecycle::internal

#endif  // SCORE_LCM_COMPONENT_TASK_HPP_INCLUDED
