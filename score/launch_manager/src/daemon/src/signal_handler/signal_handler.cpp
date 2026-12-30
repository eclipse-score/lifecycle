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
#include <cstddef>
#include <cstdint>
#include <utility>

#include "score/mw/launch_manager/common/constants.hpp"
#include "score/mw/launch_manager/common/log.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_event.hpp"
#include "score/mw/launch_manager/watchdog/critical_error.hpp"
#include "score/os/errno.h"
#include <score/expected.hpp>

namespace score::mw::lifecycle::internal
{

namespace
{

/// @brief The signals that request the shutdown of the Launch Manager.
constexpr std::array<std::int32_t, 2U> kShutdownSignals{{SIGTERM, SIGINT}};

/// @brief The signals raised by a fault of the thread itself. They are not blocked, so that they keep their action.
constexpr std::array<std::int32_t, 5U> kFaultSignals{{SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGTRAP}};

/// @brief Builds a set of the given signals.
/// @return False if the set could not be built.
template <std::size_t N>
bool makeSignalSet(
    const score::os::Signal& signal,
    const std::array<std::int32_t, N>& signal_numbers,
    sigset_t& signals)
{
    if (!signal.SigEmptySet(signals).has_value())
    {
        return false;
    }
    for (const std::int32_t signal_number : signal_numbers)
    {
        if (!signal.SigAddSet(signals, signal_number).has_value())
        {
            return false;
        }
    }
    return true;
}

/// @brief Checks the result of PthreadSigMask() and SigWait().
/// @details Both return an error number instead of -1, which the wrapper reports as a value.
bool succeeded(const score::cpp::expected<std::int32_t, score::os::Error>& result)
{
    return result.has_value() && (result.value() == 0);
}

}  // namespace

bool SignalHandler::blockSignals(const score::os::Signal& signal)
{
    sigset_t all_signals{};
    if (!signal.SigFillSet(all_signals).has_value() || !succeeded(signal.PthreadSigMask(SIG_BLOCK, all_signals)))
    {
        return false;
    }
    sigset_t fault_signals{};
    if (!makeSignalSet(signal, kFaultSignals, fault_signals))
    {
        return false;
    }
    return succeeded(signal.PthreadSigMask(SIG_UNBLOCK, fault_signals));
}

SignalHandler::SignalHandler(IComponentEventPublisher& event_publisher, std::unique_ptr<score::os::Signal> signal)
    : event_publisher_(event_publisher),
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
    if (!makeSignalSet(*signal_, kShutdownSignals, signals))
    {
        watchdog::onCriticalError(watchdog::CriticalErrorType::kOsError, "Failed to build the set of handled signals");
    }

    std::int32_t received_signal{0};
    const auto wait_result = signal_->SigWait(signals, received_signal);
    if (stop_token.stop_requested())
    {
        return;
    }
    if (!succeeded(wait_result))
    {
        watchdog::onCriticalError(watchdog::CriticalErrorType::kOsError, "Waiting for a signal failed");
    }

    LM_LOG_INFO() << "Received signal" << received_signal << ", requesting shutdown";
    static_cast<void>(event_publisher_.push(ShutdownRequested{}));
}

}  // namespace score::mw::lifecycle::internal
