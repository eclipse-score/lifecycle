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

#include "score/mw/launch_manager/process_group_manager/details/ready_condition/delay_ready_condition.hpp"
#include "score/mw/lifecycle/execution_error.h"
#include <score/stop_token.hpp>
#include <algorithm>

namespace score::mw::lifecycle::internal
{

DelayReadyCondition::DelayReadyCondition(std::chrono::milliseconds delay, bool is_self_terminating)
    : delay_(delay), is_self_terminating_(is_self_terminating)
{
}

void DelayReadyCondition::prepare() const
{
    // A termination of the previous process may still be reported after its wait has failed.
    waiter_.reset();
}

Result<void> DelayReadyCondition::wait(
    cpp::stop_token stop_token,
    [[maybe_unused]] const Handle&,
    std::chrono::milliseconds timeout) const
{
    // The wait for the delay is ended early by a termination, a stop request or the timeout.
    if (waiter_.wait_with_timeout(stop_token, std::min(delay_, timeout)))
    {
        return MakeUnexpected(ExecErrc::kGeneralError);
    }

    if (stop_token.stop_requested())
    {
        return MakeUnexpected(ExecErrc::kGeneralError);
    }

    if (delay_ > timeout)
    {
        return MakeUnexpected(ExecErrc::kTimeout);
    }

    return {};
}

void DelayReadyCondition::handleTermination(const Handle& /*handle*/, int32_t status) const
{
    // An expected exit does not prevent the delay from expiring, so the wait continues.
    if (is_self_terminating_ && (status == 0))
    {
        return;
    }
    waiter_.terminated();
}

}  // namespace score::mw::lifecycle::internal
