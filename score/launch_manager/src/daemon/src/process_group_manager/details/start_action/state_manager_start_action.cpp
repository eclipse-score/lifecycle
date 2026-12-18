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

#include "score/mw/launch_manager/process_group_manager/details/start_action/state_manager_start_action.hpp"
#include "score/mw/launch_manager/common/identifier_hash.hpp"
#include "score/mw/launch_manager/common/log.hpp"
#include "score/mw/launch_manager/process_group_manager/icomponent.hpp"
#include "score/mw/lifecycle/execution_error.h"
#include "score/result/error.h"
#include <score/assert.hpp>
#include <score/stop_token.hpp>
#include <utility>

namespace score::mw::lifecycle::internal
{

StateManagerStartAction::StateManagerStartAction(
    std::unique_ptr<const IStartAction> inner,
    IControlService& control_service)
    : inner_(std::move(inner)), control_service_(control_service)
{
    SCORE_LANGUAGE_FUTURECPP_ASSERT_MESSAGE(inner_ != nullptr, "StateManagerStartAction requires an inner action");
}

Result<StartedResource> StateManagerStartAction::start(cpp::stop_token stop_token, IComponent& component) const
{
    const Result<void> offered = control_service_.ensureOffered();
    if (!offered.has_value())
    {
        LM_LOG_ERROR() << "Not starting State Manager" << component.getIdentifier().get_name()
                       << "because the control service could not be offered:" << offered.error().Message();
        return MakeUnexpected(ExecErrc::kGeneralError);
    }

    return inner_->start(std::move(stop_token), component);
}

}  // namespace score::mw::lifecycle::internal
