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

#ifndef SCORE_LCM_IGRAPH_HPP_INCLUDED
#define SCORE_LCM_IGRAPH_HPP_INCLUDED

#include "score/mw/launch_manager/common/identifier_hash.hpp"
#include "score/mw/lifecycle/run_target_activation_source.hpp"

namespace score::mw::lifecycle::internal
{

/// @brief Graph operations available to global recovery actions.
class IGraph
{
  public:
    virtual ~IGraph() = default;

    /// @brief Replaces the pending Run Target and records the activation source.
    /// @return The previous pending Run Target.
    virtual IdentifierHash setPendingState(IdentifierHash new_state, RunTargetActivationSource source) = 0;

    /// @brief Records the current time as the start of a state transition request.
    virtual void setRequestStartTime() = 0;

    /// @brief Cancels the ongoing transition or component recovery.
    virtual void cancel() = 0;

    /// @brief Switches to @p target as a recovery action, aborting any ongoing transition or component recovery.
    /// @details The target is activated once the abort has completed. Run Target requests which are queued
    ///          elsewhere are not affected.
    /// @return False if @p target is not a Run Target of this graph; nothing is changed in that case.
    virtual bool switchTo(IdentifierHash target) = 0;
};

}  // namespace score::mw::lifecycle::internal

#endif  // SCORE_LCM_IGRAPH_HPP_INCLUDED
