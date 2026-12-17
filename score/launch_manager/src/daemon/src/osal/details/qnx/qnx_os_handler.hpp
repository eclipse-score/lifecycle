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

#ifndef QNX_OS_HANDLER_HPP_INCLUDED
#define QNX_OS_HANDLER_HPP_INCLUDED

#include <sys/siginfo.h>
#include <atomic>
#include <cstdint>
#include <memory>

#include "score/mw/launch_manager/osal/ios_handler.hpp"
#include "score/mw/launch_manager/osal/process_termination_listener.hpp"
#include "score/os/qnx/channel.h"
#include "score/os/qnx/neutrino.h"
#include "score/os/qnx/procmgr.h"
#include "score/os/sys_wait.h"
#include <score/jthread.hpp>

namespace score::mw::lifecycle::internal::osal
{

/// @brief The QnxOsHandler notifies an IProcessTerminationListener when a process started by the Launch Manager
/// terminates, including processes that detached from the Launch Manager with procmgr_daemon().
///
/// It subscribes to the process death notifications of the process manager, which are sent for every process of the
/// system, and handles them on its own thread. On the death notification of a PID, it reaps the PID if it is a child
/// of the Launch Manager and reports it to the listener; other PIDs are ignored.
///
/// A process that called procmgr_daemon() stays waitable by the Launch Manager until it is reaped: procmgr_daemon()
/// leaves an "exited" wait record for the parent while the process keeps running. Therefore the QnxOsHandler never
/// waits for a PID without a death notification for it, which would report a running daemon as terminated. For a
/// daemon that exits normally, the reported status is the one passed to procmgr_daemon(), not its real exit status.
class QnxOsHandler final : public IOsHandler
{
  public:
    /// @brief OS interfaces used by the QnxOsHandler. Default to the production implementations; mocks can be
    /// injected for testing.
    struct OS
    {
        score::os::SysWait& sys_wait = score::os::SysWait::instance();
        score::os::qnx::Neutrino& neutrino = score::os::qnx::Neutrino::instance();
        score::os::Channel& channel = score::os::Channel::instance();
        score::os::ProcMgr& procmgr = score::os::ProcMgr::instance();
    };

    /// @brief Creates a QnxOsHandler, subscribes to process death notifications and starts its thread.
    /// Production code uses IOsHandler::create().
    /// @param listener Receives the terminations of the child processes. Must outlive the QnxOsHandler.
    /// @param os OS interfaces to use. Pass OS{} for the production implementations.
    /// @return The running QnxOsHandler, or nullptr if any setup step failed.
    static std::unique_ptr<QnxOsHandler> create(IProcessTerminationListener& listener, const OS& os);

    /// @brief Stops and joins the thread, then releases the notification and channel resources.
    ~QnxOsHandler() override;

    QnxOsHandler(const QnxOsHandler&) = delete;
    QnxOsHandler& operator=(const QnxOsHandler&) = delete;
    QnxOsHandler(QnxOsHandler&&) = delete;
    QnxOsHandler& operator=(QnxOsHandler&&) = delete;

  private:
    QnxOsHandler(IProcessTerminationListener& listener, const OS& os);

    /// @brief Creates the channel, subscribes to process death notifications and starts the thread.
    /// @return true on success, false if any step failed. The destructor releases what was set up so far.
    bool init();

    /// @brief Main run function of the thread: receives and dispatches pulses until the stop pulse arrives.
    /// If receiving fails outside of destruction, process terminations can no longer be detected, so it reports a
    /// critical error via watchdog::onCriticalError(), which does not return.
    void run();

    /// @brief Handles the death notification of @p pid, which may be any process of the system.
    /// Reaps @p pid if it is a child of the Launch Manager and reports it to the listener.
    void handleProcessDeath(ProcessID pid);

    /// @brief Sends the stop pulse to the own channel.
    /// @return true if the pulse was sent, false otherwise.
    bool sendStopPulse();

    /// @brief Receives the terminations of the child processes.
    IProcessTerminationListener& listener_;

    /// @brief OS interfaces used to receive the notifications and reap the processes.
    const OS os_;

    /// @brief Channel receiving the pulses, -1 if not created.
    std::int32_t channel_id_{-1};

    /// @brief Side channel connection to channel_id_, -1 if not attached.
    std::int32_t connection_id_{-1};

    /// @brief Event registered for the process death notification.
    sigevent death_event_{};

    /// @brief True if death_event_ is registered with the process manager.
    bool death_event_registered_{false};

    /// @brief Handle of the process death notification, -1 if not subscribed.
    std::int32_t notification_id_{-1};

    /// @brief Set by the destructor before it destroys the channel to end the thread, so that the thread does not
    /// report the resulting receive failure as a critical error.
    std::atomic<bool> stopping_{false};

    /// @brief Thread object to manage execution of the run method.
    score::cpp::jthread os_handler_{};
};

}  // namespace score::mw::lifecycle::internal::osal

#endif  // QNX_OS_HANDLER_HPP_INCLUDED
