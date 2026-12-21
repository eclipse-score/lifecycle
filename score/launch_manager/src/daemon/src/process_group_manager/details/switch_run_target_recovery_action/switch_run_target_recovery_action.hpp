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

#ifndef SCORE_LCM_SWITCH_RUN_TARGET_RECOVERY_ACTION_HPP_INCLUDED
#define SCORE_LCM_SWITCH_RUN_TARGET_RECOVERY_ACTION_HPP_INCLUDED

#include "score/mw/launch_manager/common/identifier_hash.hpp"
#include "score/mw/launch_manager/process_group_manager/details/global_recovery_action/iglobal_recovery_action.hpp"

namespace score::mw::lifecycle::internal
{

/// @brief Recover by switching to a configured Run Target.
/// @details The switch only initiates the transition; it is carried out by the graph once the ongoing transition or
///          component recovery has been aborted. Queued Run Target activations are not touched, so they are serviced
///          once the recovery has finished.
class SwitchRunTargetRecoveryAction final : public IGlobalRecoveryAction
{
  public:
    explicit SwitchRunTargetRecoveryAction(IdentifierHash target) : target_{target}
    {
    }

    /// @return kSuccess if the switch was initiated, kFailure if the Run Target is invalid.
    IComponent::RequestResult recover(cpp::stop_token /* stop_token */, IGraph& graph) const override
    {
        return graph.switchTo(target_) ? IComponent::RequestResult::kSuccess : IComponent::RequestResult::kFailure;
    }

  private:
    IdentifierHash target_;
};

}  // namespace score::mw::lifecycle::internal

#endif  // SCORE_LCM_SWITCH_RUN_TARGET_RECOVERY_ACTION_HPP_INCLUDED
