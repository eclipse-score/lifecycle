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

#ifndef SCORE_LCM_DELAY_READY_CONDITION_HPP_INCLUDED
#define SCORE_LCM_DELAY_READY_CONDITION_HPP_INCLUDED

#include "score/mw/launch_manager/process_group_manager/details/handle.hpp"
#include "score/mw/launch_manager/process_group_manager/details/ready_condition/iready_condition.hpp"
#include "score/mw/launch_manager/process_group_manager/details/ready_condition/termination_waiter.hpp"
#include "score/result/result.h"
#include <chrono>
#include <cstdint>

namespace score::mw::lifecycle::internal
{

/// @brief A ready condition which is met once a fixed delay has expired.
/// @details This may be useful for components which have no observable ready state, i.e. which neither
///          report kRunning nor create a file which could be waited for.
class DelayReadyCondition final : public IReadyCondition
{
  public:
    /// @brief Creates a new delay ready condition.
    /// @param delay The time to wait before the component is considered ready.
    /// @param is_self_terminating Whether the process is expected to exit on its own. Its successful exit
    ///                            then does not end the wait, see handleTermination().
    explicit DelayReadyCondition(std::chrono::milliseconds delay, bool is_self_terminating);

    /// @brief Prepare the ready condition for a new activation.
    /// @details Discards a termination left over from a previous activation.
    void prepare() const override;

    /// @brief Wait until the delay has expired.
    /// @param stop_token Token which can be used to interrupt the wait.
    /// @param handle The resource to wait on.
    /// @param timeout The maximum duration to wait for the delay.
    /// @return Success once the delay has expired,
    ///         kTimeout if the delay is longer than the timeout,
    ///         kGeneralError if the process terminated during the delay (see handleTermination())
    ///         or a stop was requested.
    Result<void> wait(cpp::stop_token stop_token, const Handle& handle, std::chrono::milliseconds timeout)
        const override;

    /// @brief Notify the ready condition that the component has already terminated.
    /// @details Ends a running wait() with an error, unless the process is self-terminating and exited
    ///          with status 0.
    /// @param handle The component that terminated.
    /// @param status Exit code of the component.
    void handleTermination(const Handle& handle, int32_t status) const override;

  private:
    /// @brief The time to wait before the component is considered ready.
    const std::chrono::milliseconds delay_;

    /// @brief Whether a successful exit of the process is expected, and therefore does not end the wait.
    const bool is_self_terminating_;

    /// @brief Synchronises the terminating thread with the waiting thread.
    /// @note Mutable because the IReadyCondition API is const. The waiter is thread-safe.
    mutable TerminationWaiter waiter_;
};

}  // namespace score::mw::lifecycle::internal

#endif  // SCORE_LCM_DELAY_READY_CONDITION_HPP_INCLUDED
