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

#ifndef SCORE_LCM_STATE_MANAGER_START_ACTION_HPP_INCLUDED
#define SCORE_LCM_STATE_MANAGER_START_ACTION_HPP_INCLUDED

#include "score/mw/launch_manager/process_group_manager/details/start_action/istart_action.hpp"
#include "score/mw/launch_manager/process_group_manager/icontrol_service.hpp"
#include "score/result/result.h"
#include <memory>

namespace score::mw::lifecycle::internal
{

/// @brief A start action which offers the control service before it starts a State Manager.
/// @details The State Manager is the only client of the service, so the service is only needed once one is started.
class StateManagerStartAction final : public IStartAction
{
  public:
    /// @brief Creates a new State Manager start action.
    /// @param inner The action which starts the State Manager itself.
    /// @param control_service The service to offer before the State Manager is started.
    StateManagerStartAction(std::unique_ptr<const IStartAction> inner, IControlService& control_service);

    /// @brief Offer the control service, then start the State Manager.
    /// @param stop_token Token which can be used to interrupt the action.
    /// @param component The component which owns the process.
    /// @return The result of the inner action, or an error without starting anything if the service could not be
    ///         offered.
    Result<StartedResource> start(cpp::stop_token stop_token, IComponent& component) const override;

  private:
    /// @brief The action which starts the State Manager itself.
    std::unique_ptr<const IStartAction> inner_;

    /// @brief The service to offer before the State Manager is started.
    IControlService& control_service_;
};

}  // namespace score::mw::lifecycle::internal

#endif  // SCORE_LCM_STATE_MANAGER_START_ACTION_HPP_INCLUDED
