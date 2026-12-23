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

#include <memory>

#include "score/mw/launch_manager/process_group_manager/details/icomponent_event_publisher_consumer.hpp"
#include "score/os/utils/signal.h"
#include "score/os/utils/signal_impl.h"
#include <score/jthread.hpp>
#include <score/stop_token.hpp>

namespace score::mw::lifecycle::internal
{

/// @brief Receives the signals handled by the Launch Manager on a dedicated thread and turns them into a
/// ShutdownRequested event.
/// @details The handled signals are SIGTERM and SIGINT. The signals must be blocked with blockSignals() before any
/// other thread is started, so that every thread inherits the mask and only this thread receives the handled signals.
/// The other blocked signals are never received and have no effect.
class SignalHandler final
{
  public:
    /// @brief Blocks all signals in the calling thread, except the signals raised by a fault of the thread itself
    /// (e.g. SIGSEGV). Threads started afterwards inherit the mask.
    /// @param signal OS abstraction used to build and apply the signal mask.
    /// @return False if the signal mask could not be applied.
    [[nodiscard]] static bool blockSignals(const score::os::Signal& signal);

    /// @brief Starts the signal handler thread.
    /// @param event_publisher Receives ShutdownRequested once when a handled signal is received. The thread ends
    /// afterwards, a shutdown once requested is always completed. Must outlive the signal handler.
    /// @param signal OS abstraction used to wait for the signals and to stop the thread.
    explicit SignalHandler(
        IComponentEventPublisher& event_publisher,
        std::unique_ptr<score::os::Signal> signal = std::make_unique<score::os::SignalImpl>());

    /// @brief Stops the signal handler thread, if it is still waiting, and joins it.
    ~SignalHandler();

    SignalHandler(const SignalHandler&) = delete;
    SignalHandler& operator=(const SignalHandler&) = delete;
    SignalHandler(SignalHandler&&) = delete;
    SignalHandler& operator=(SignalHandler&&) = delete;

  private:
    /// @brief Waits for a handled signal and publishes ShutdownRequested, unless a stop was requested.
    /// @details Reports a critical error if the signals cannot be waited for, as the shutdown could not be requested.
    void run(const score::cpp::stop_token& stop_token);

    /// @brief Receives ShutdownRequested when a handled signal is received.
    IComponentEventPublisher& event_publisher_;

    /// @brief OS abstraction used to wait for the signals and to stop the thread.
    std::unique_ptr<score::os::Signal> signal_;

    /// @brief The signal handler thread. Declared last, so that it starts after and is joined before the members it
    /// uses.
    score::cpp::jthread thread_;
};

}  // namespace score::mw::lifecycle::internal

#endif  // SCORE_LCM_SIGNAL_HANDLER_HPP_INCLUDED
