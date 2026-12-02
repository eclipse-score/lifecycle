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

#ifndef SCORE_LCM_TERMINATION_WAITER_HPP_INCLUDED
#define SCORE_LCM_TERMINATION_WAITER_HPP_INCLUDED

#include "score/concurrency/condition_variable.h"
#include <score/stop_token.hpp>
#include <chrono>
#include <condition_variable>
#include <mutex>

namespace score::mw::lifecycle::internal
{

/// @brief Allow a thread to wait for a process to terminate.
/// @note Notification of a terminated process must be provided by calling terminated(),
/// from a seperate thread from the waiter.
/// @note Compatible with stop tokens. A stopped token will unblock the waiting thread.
class TerminationWaiter
{
  public:
    /// @brief Constructor
    TerminationWaiter();
    /// @brief Destructor
    ~TerminationWaiter();

    /// @brief Deleted copy constructor
    /// @note @ref TerminationWaiter is not copyable by design
    TerminationWaiter(const TerminationWaiter&) = delete;
    /// @brief Deleted copy assignment operator
    /// @note @ref TerminationWaiter is not copyable by design
    TerminationWaiter& operator=(const TerminationWaiter&) = delete;

    /// @brief Deleted move constructor
    /// @note @ref TerminationWaiter is not movable by design
    TerminationWaiter(TerminationWaiter&& other) = delete;
    /// @brief Deleted move assignment operator
    /// @note @ref TerminationWaiter is not movable by design
    TerminationWaiter& operator=(TerminationWaiter&& other) = delete;

    /// @brief Should be called when a process terminates, to unblock the wait_with_timeout call.
    /// @note As wait_with_timeout is blocking, a call to terminated() should be made from another thread.
    /// @note May throw when locking
    void terminated() noexcept(false);

    /// @brief Clears a previous termination notification. Must be called before (re)starting the process,
    /// otherwise a stale notification makes later waits return immediately.
    /// @note May throw when locking
    void reset() noexcept(false);

    /// @brief Wait for termination of the process, timeout, or stop via stop_token.
    /// @param stop_token Token which can be used to interrupt the wait.
    /// @param rel_timeout_ms The maximum duration to wait.
    /// @return True if terminated, false otherwise.
    bool wait_with_timeout(const score::cpp::stop_token& stop_token, const std::chrono::milliseconds& rel_timeout_ms);

    /// @brief Wait for termination of the process or timeout.
    /// @param rel_timeout_ms The maximum duration to wait.
    /// @return True if terminated, false otherwise.
    bool wait_with_timeout(const std::chrono::milliseconds& rel_timeout_ms);

  private:
    /// @brief Mutex to protect access to is_terminated_
    std::mutex terminated_mutex_;

    /// @brief True if terminated() has been called, false otherwise
    bool is_terminated_{false};

    /// @brief Condition variable used to wait for terminated() to be called
    concurrency::InterruptibleConditionalVariableBasic<std::mutex, std::condition_variable> terminated_cv_;
};

}  // namespace score::mw::lifecycle::internal

#endif  // SCORE_LCM_TERMINATION_WAITER_HPP_INCLUDED
