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

#ifndef SCORE_LCM_ILOCAL_RECOVERY_ACTION_HPP_INCLUDED
#define SCORE_LCM_ILOCAL_RECOVERY_ACTION_HPP_INCLUDED

#include "score/mw/launch_manager/process_group_manager/icomponent.hpp"
#include <score/stop_token.hpp>

namespace score::mw::lifecycle::internal
{

/// @brief An action which describes how to recover after a failure.
/// @details A local recovery action acts on a specific component,
///          and runs on a worker thread.
class ILocalRecoveryAction
{
  public:
    virtual ~ILocalRecoveryAction() = default;

    /// @brief Recover @p component according to this action.
    /// @param stop_token Token which can be stopped to exit the action early.
    /// @param component The component to recover.
    /// @return The result of the recovery action.
    virtual IComponent::RequestResult recover(cpp::stop_token stop_token, IComponent& component) const = 0;
};

}  // namespace score::mw::lifecycle::internal

#endif  // SCORE_LCM_ILOCAL_RECOVERY_ACTION_HPP_INCLUDED
