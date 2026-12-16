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

#include "score/mw/launch_manager/signal_handler/signal_handler.hpp"

#include <array>
#include <csignal>
#include <cstdint>
#include <utility>

#include "score/mw/launch_manager/common/constants.hpp"
#include "score/mw/launch_manager/common/log.hpp"
#include "score/os/errno.h"
#include <score/expected.hpp>

namespace score::mw::lifecycle::internal
{

namespace
{

/// @brief The signals that request the shutdown of the Launch Manager.
constexpr std::array<std::int32_t, 2U> kShutdownSignals{{SIGTERM, SIGINT}};

/// @brief Builds the set of the handled signals.
/// @return False if the set could not be built.
bool makeHandledSignalSet(const score::os::Signal& signal, sigset_t& signals)
{
    if (!signal.SigEmptySet(signals).has_value())
    {
        return false;
    }
    for (const std::int32_t signal_number : kShutdownSignals)
    {
        if (!signal.SigAddSet(signals, signal_number).has_value())
        {
            return false;
        }
    }
    return true;
}

}  // namespace

bool SignalHandler::blockHandledSignals(const score::os::Signal& signal)
{
    sigset_t signals{};
    // SIGCHLD is blocked as well: only the OsHandler thread receives it, by waiting for it.
    if (!makeHandledSignalSet(signal, signals) || !signal.SigAddSet(signals, SIGCHLD).has_value())
    {
        return false;
    }
    return signal.PthreadSigMask(SIG_BLOCK, signals).has_value();
}

SignalHandler::SignalHandler(ShutdownCallback on_shutdown, std::unique_ptr<score::os::Signal> signal)
    : on_shutdown_(std::move(on_shutdown)),
      signal_(std::move(signal)),
      thread_(
          score::cpp::jthread::stack_size_hint{kSignalHandlerThreadStackSize},
          score::cpp::jthread::name_hint{"lm_signal"},
          [this](const score::cpp::stop_token& stop_token) {
              run(stop_token);
          })
{
}

SignalHandler::~SignalHandler()
{
    static_cast<void>(thread_.request_stop());
    // Wakes the thread if it is still waiting. If it has already ended, the signal stays pending, because every thread
    // blocks it.
    if (!signal_->SendSelfSigterm().has_value())
    {
        LM_LOG_ERROR() << "Failed to stop the signal handler thread";
    }
    thread_.join();
}

void SignalHandler::run(const score::cpp::stop_token& stop_token)
{
    sigset_t signals{};
    if (!makeHandledSignalSet(*signal_, signals))
    {
        LM_LOG_ERROR() << "Failed to build the set of handled signals";
        return;
    }

    std::int32_t received_signal{0};
    const auto wait_result = signal_->SigWait(signals, received_signal);
    if (stop_token.stop_requested())
    {
        return;
    }
    if (!wait_result.has_value())
    {
        LM_LOG_ERROR() << "Waiting for a signal failed";
        return;
    }

    LM_LOG_INFO() << "Received signal" << received_signal << ", requesting shutdown";
    on_shutdown_();
}

}  // namespace score::mw::lifecycle::internal
