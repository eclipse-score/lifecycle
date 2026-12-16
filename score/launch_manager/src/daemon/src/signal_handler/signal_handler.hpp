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

#ifndef SCORE_LCM_SIGNAL_HANDLER_HPP_INCLUDED
#define SCORE_LCM_SIGNAL_HANDLER_HPP_INCLUDED

#include <functional>
#include <memory>

#include "score/os/utils/signal.h"
#include "score/os/utils/signal_impl.h"
#include <score/jthread.hpp>
#include <score/stop_token.hpp>

namespace score::mw::lifecycle::internal
{

/// @brief Receives the signals handled by the Launch Manager on a dedicated thread and turns them into a shutdown
/// request.
/// @details The handled signals are SIGTERM and SIGINT. They must be blocked with blockHandledSignals() before any
/// other thread is started, so that every thread inherits the mask and only this thread receives them.
class SignalHandler final
{
  public:
    /// @brief Called on the signal handler thread when a handled signal is received.
    using ShutdownCallback = std::function<void()>;

    /// @brief Blocks the handled signals and SIGCHLD in the calling thread. Threads started afterwards inherit the
    /// mask. SIGCHLD is received by the OsHandler thread, which waits for it.
    /// @param signal OS abstraction used to build and apply the signal mask.
    /// @return False if the signal mask could not be applied.
    [[nodiscard]] static bool blockHandledSignals(const score::os::Signal& signal);

    /// @brief Starts the signal handler thread.
    /// @param on_shutdown Called once when a handled signal is received. The thread ends afterwards, a shutdown
    /// once requested is always completed.
    /// @param signal OS abstraction used to wait for the signals and to stop the thread.
    explicit SignalHandler(
        ShutdownCallback on_shutdown,
        std::unique_ptr<score::os::Signal> signal = std::make_unique<score::os::SignalImpl>());

    /// @brief Stops the signal handler thread, if it is still waiting, and joins it.
    ~SignalHandler();

    SignalHandler(const SignalHandler&) = delete;
    SignalHandler& operator=(const SignalHandler&) = delete;
    SignalHandler(SignalHandler&&) = delete;
    SignalHandler& operator=(SignalHandler&&) = delete;

  private:
    /// @brief Waits for a handled signal and calls the shutdown callback, unless a stop was requested.
    void run(const score::cpp::stop_token& stop_token);

    /// @brief Called when a handled signal is received.
    ShutdownCallback on_shutdown_;

    /// @brief OS abstraction used to wait for the signals and to stop the thread.
    std::unique_ptr<score::os::Signal> signal_;

    /// @brief The signal handler thread. Declared last, so that it starts after and is joined before the members it
    /// uses.
    score::cpp::jthread thread_;
};

}  // namespace score::mw::lifecycle::internal

#endif  // SCORE_LCM_SIGNAL_HANDLER_HPP_INCLUDED
