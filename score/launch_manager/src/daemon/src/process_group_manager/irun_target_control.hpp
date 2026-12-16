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

#ifndef SCORE_LCM_IRUN_TARGET_CONTROL
#define SCORE_LCM_IRUN_TARGET_CONTROL

#include "score/mw/launch_manager/common/identifier_hash.hpp"
#include "score/mw/lifecycle/run_target_activation_source.hpp"
#include "score/result/result.h"

namespace score::mw::lifecycle::internal
{

/// @brief Callback receiving the newly active Run Target and the reason it was activated.
using ActivationCallbackT = std::function<void(IdentifierHash, RunTargetActivationSource)>;

/// @brief Interface to query the active Run Target, to request a new one and to request a shutdown.
class IRunTargetControl
{
  public:
    /// @brief Get the active Run Target, or an error if we are currently
    ///        in transition.
    [[nodiscard]] virtual score::Result<IdentifierHash> getActiveRunTarget() const noexcept = 0;

    /// @brief Request activation of a Run Target.
    /// @param run_target Identifier of the requested Run Target.
    /// @param force Whether to discard queued requests and cancel a conflicting ongoing transition
    ///              instead of waiting for the current activation to finish.
    [[nodiscard]] virtual score::Result<void> setRequestedRunTarget(IdentifierHash run_target, bool force) noexcept = 0;

    /// @brief Register a callback to be fired when the active Run Target changes.
    virtual void registerActiveRunTargetCallback(ActivationCallbackT callback) noexcept = 0;

    /// @brief Request a regular shutdown, with the same effect as SIGTERM.
    /// @details Returns immediately; the shutdown runs on the main thread. Repeated requests have no further effect.
    /// @return kShuttingDown if a fast shutdown was already requested.
    [[nodiscard]] virtual score::Result<void> requestShutdown() noexcept = 0;

    /// @brief Request a fast shutdown: the Launch Manager exits without stopping any process it started.
    /// @details Returns immediately; the shutdown runs on the main thread. setRequestedRunTarget() fails with
    ///          kShuttingDown afterwards.
    /// @return kShuttingDown if a shutdown, regular or fast, was already requested.
    [[nodiscard]] virtual score::Result<void> requestFastShutdown() noexcept = 0;
};

}  // namespace score::mw::lifecycle::internal

#endif  // SCORE_LCM_IRUN_TARGET_CONTROL
