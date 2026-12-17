/********************************************************************************
 * Copyright (c) 2025 Contributors to the Eclipse Foundation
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
#include "score/mw/launch_manager/process_group_manager/details/process/os_handler.hpp"

#include "score/mw/launch_manager/common/log.hpp"
#include "score/mw/launch_manager/watchdog/critical_error.hpp"
#include <pthread.h>
#include <sys/wait.h>
#include <thread>
#include <utility>

namespace score::mw::lifecycle::internal
{

namespace
{

/// @brief Does nothing. SIGCHLD is blocked in every thread, so it never runs: it only makes sure that SIGCHLD is
/// neither ignored nor discarded, but stays pending until the OsHandler waits for it.
void ignoreChildSignal(int)
{
}

/// @brief Builds the set that contains only SIGCHLD.
/// @return False if the set could not be built.
bool makeChildSignalSet(const score::os::Signal& signal, sigset_t& signals)
{
    return signal.SigEmptySet(signals).has_value() && signal.SigAddSet(signals, SIGCHLD).has_value();
}

/// @brief Checks the result of a function that returns an error number instead of -1, like pthread_sigmask() and
/// sigwait(). The OSAL only maps -1 to an error, so such an error arrives as a value other than 0.
/// @return True if the function succeeded.
bool succeeded(const score::cpp::expected<std::int32_t, score::os::Error>& result)
{
    return result.has_value() && (result.value() == 0);
}

}  // namespace

OsHandler::OsHandler(SafeProcessMap& map, score::os::SysWait& sys_wait, std::unique_ptr<score::os::Signal> signal)
    : safe_process_map_(map), sys_wait_(sys_wait), signal_(std::move(signal))
{
    // A SIGCHLD set to SIG_IGN, e.g. inherited from the parent, would reap terminated child processes
    // automatically, so their exit status could not be collected.
    struct sigaction child_action{};
    child_action.sa_handler = ignoreChildSignal;
    // No SA_RESTART: QNX does not support it, and the handler never runs, because every thread blocks SIGCHLD.
    child_action.sa_flags = SA_NOCLDSTOP;
    if (!signal_->SigEmptySet(child_action.sa_mask).has_value() ||
        !signal_->SigAction(SIGCHLD, child_action, previous_child_action_).has_value())
    {
        // If SIGCHLD stays ignored, no termination of a child process is ever reported.
        watchdog::onCriticalError(
            watchdog::CriticalErrorType::kGeneralError, "OsHandler: failed to set the action for SIGCHLD");
    }

    os_handler_ = score::cpp::jthread{
        score::cpp::jthread::name_hint{"os_handler"}, [this](const score::cpp::stop_token& stop_token) {
            run(stop_token);
        }};
}

OsHandler::~OsHandler()
{
    static_cast<void>(os_handler_.request_stop());
    // Wakes the thread if it is waiting for SIGCHLD. The thread blocks SIGCHLD itself, so the signal stays pending
    // if it is not waiting yet, and it notices the stop request before it waits again.
    if (pthread_kill(os_handler_.native_handle(), SIGCHLD) != 0)
    {
        LM_LOG_ERROR() << "OsHandler: failed to wake the thread for stopping it";
    }
    os_handler_.join();

    struct sigaction unused_action{};
    static_cast<void>(signal_->SigAction(SIGCHLD, previous_child_action_, unused_action));
}

void OsHandler::run(const score::cpp::stop_token& stop_token)
{
    sigset_t child_signal{};
    // Blocked here as well, so that the SIGCHLD sent to this thread for stopping it is never discarded, even if
    // other threads do not block it.
    bool waits_for_signal =
        makeChildSignalSet(*signal_, child_signal) && succeeded(signal_->PthreadSigMask(SIG_BLOCK, child_signal));
    if (!waits_for_signal)
    {
        LM_LOG_ERROR() << "OsHandler: cannot wait for SIGCHLD, collecting terminated child processes periodically";
    }

    while (!stop_token.stop_requested())
    {
        // Also collects the child processes that terminated before this thread waited for SIGCHLD.
        collectTerminatedChildren();

        if (waits_for_signal)
        {
            std::int32_t received_signal{0};
            if (succeeded(signal_->SigWait(child_signal, received_signal)))
            {
                continue;
            }
            LM_LOG_ERROR() << "OsHandler: waiting for SIGCHLD failed, collecting terminated child processes "
                              "periodically";
            waits_for_signal = false;
        }
        std::this_thread::sleep_for(OS_HANDLER_LOOP_DELAY);
    }
}

void OsHandler::collectTerminatedChildren()
{
    while (true)
    {
        std::int32_t wait_status{0};
        const auto result = sys_wait_.waitpid(-1, &wait_status, WNOHANG);
        if (!result.has_value() || (result.value() <= 0))
        {
            // No child process has terminated (0), or there is none (ECHILD).
            return;
        }
        reportTermination(result.value(), wait_status);
    }
}

void OsHandler::reportTermination(const pid_t pid, const std::int32_t wait_status)
{
    if (WIFSTOPPED(wait_status) || WIFCONTINUED(wait_status))
    {
        // Child was stopped or continues, not terminated. Nothing to do.
        return;
    }
    if (WIFEXITED(wait_status))
    {
        LM_LOG_DEBUG() << "PID" << pid << "exited with exit code" << WEXITSTATUS(wait_status);
    }
    else if (WIFSIGNALED(wait_status))
    {
        LM_LOG_DEBUG() << "PID" << pid << "was killed by signal" << WTERMSIG(wait_status);
    }
    if (score::mw::lifecycle::internal::SafeProcessMapReturnType::kInsertionError ==
        safe_process_map_.findTerminated(pid, wait_status))
    {
        LM_LOG_ERROR() << "No more resources available to track process with PID" << pid
                       << "(SafeProcessMap capacity exceeded).";
    }
}

}  // namespace score::mw::lifecycle::internal
