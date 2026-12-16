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

#include "score/mw/launch_manager/osal/details/qnx/qnx_os_handler.hpp"

#include <sys/neutrino.h>
#include <sys/procmgr.h>
#include <sys/wait.h>
#include <cerrno>

#include "score/mw/launch_manager/common/log.hpp"
#include "score/mw/launch_manager/watchdog/critical_error.hpp"

namespace score::mw::lifecycle::internal::osal
{

namespace
{
/// @brief Pulse code of the process death notification. The process manager sets the pulse value to the pid.
constexpr std::int32_t kDeathPulseCode{_PULSE_CODE_MINAVAIL};

/// @brief Pulse code sent by the destructor to stop the thread.
constexpr std::int32_t kStopPulseCode{_PULSE_CODE_MINAVAIL + 1};

/// @brief MsgSendPulse() priority that uses the priority of the calling thread.
constexpr std::int32_t kCallerPriority{-1};
}  // namespace

std::unique_ptr<QnxOsHandler> QnxOsHandler::create(IProcessTerminationListener& listener, const OS& os)
{
    // The constructor is private, so std::make_unique cannot be used.
    std::unique_ptr<QnxOsHandler> handler{new QnxOsHandler(listener, os)};
    if (!handler->init())
    {
        // The destructor releases the resources that were set up before the failing step.
        return nullptr;
    }
    return handler;
}

QnxOsHandler::QnxOsHandler(IProcessTerminationListener& listener, const OS& os) : listener_(listener), os_(os)
{
}

QnxOsHandler::~QnxOsHandler()
{
    if (os_handler_.joinable())
    {
        const bool stop_pulse_sent = sendStopPulse();
        if (!stop_pulse_sent)
        {
            // Destroying the channel makes the thread's receive fail, which ends the thread as well. The flag tells the
            // thread that the failure is intended and must not be reported as a critical error.
            stopping_.store(true, std::memory_order_release);
            static_cast<void>(os_.neutrino.ChannelDestroy(channel_id_));
        }
        os_handler_.join();
        if (!stop_pulse_sent)
        {
            channel_id_ = -1;
        }
    }
    if (notification_id_ != -1)
    {
        static_cast<void>(os_.procmgr.procmgr_event_notify_delete(notification_id_));
    }
    if (death_event_registered_)
    {
        static_cast<void>(os_.channel.MsgUnregisterEvent(&death_event_));
    }
    if (connection_id_ != -1)
    {
        static_cast<void>(os_.channel.ConnectDetach(connection_id_));
    }
    if (channel_id_ != -1)
    {
        static_cast<void>(os_.neutrino.ChannelDestroy(channel_id_));
    }
}

bool QnxOsHandler::init()
{
    const auto channel_id = os_.neutrino.ChannelCreate(score::os::qnx::Neutrino::ChannelFlag::kPrivate);
    if (!channel_id.has_value())
    {
        LM_LOG_ERROR() << "OS handler: ChannelCreate failed:" << channel_id.error().ToString();
        return false;
    }
    channel_id_ = channel_id.value();

    const auto connection_id = os_.channel.ConnectAttach(0U, 0, channel_id_, _NTO_SIDE_CHANNEL, 0);
    if (!connection_id.has_value())
    {
        LM_LOG_ERROR() << "OS handler: ConnectAttach failed:" << connection_id.error().ToString();
        return false;
    }
    connection_id_ = connection_id.value();

    SIGEV_PULSE_INIT(&death_event_, connection_id_, SIGEV_PULSE_PRIO_INHERIT, kDeathPulseCode, 0);
    // Lets the process manager replace the pulse value with the pid of the terminated process.
    SIGEV_MAKE_UPDATEABLE(&death_event_);
    const auto registered = os_.channel.MsgRegisterEvent(&death_event_, SYSMGR_COID);
    if (!registered.has_value())
    {
        LM_LOG_ERROR() << "OS handler: MsgRegisterEvent failed:" << registered.error().ToString();
        return false;
    }
    death_event_registered_ = true;

    const auto notification_id = os_.procmgr.procmgr_event_notify_add(PROCMGR_EVENT_PROCESS_DEATH, &death_event_);
    if (!notification_id.has_value())
    {
        LM_LOG_ERROR() << "OS handler: procmgr_event_notify_add failed:" << notification_id.error().ToString();
        return false;
    }
    notification_id_ = notification_id.value();

    os_handler_ = score::cpp::jthread{score::cpp::jthread::name_hint{"os_handler"}, &QnxOsHandler::run, this};
    return true;
}

void QnxOsHandler::run()
{
    while (true)
    {
        _pulse pulse{};
        const auto received = os_.channel.MsgReceivePulse(channel_id_, &pulse, sizeof(pulse), nullptr);
        if (!received.has_value())
        {
            if (received.error().GetOsDependentErrorCode() == EINTR)
            {
                continue;
            }
            if (stopping_.load(std::memory_order_acquire))
            {
                // The destructor destroyed the channel to end the thread.
                return;
            }
            // Without the death notifications, the Launch Manager can no longer supervise its processes.
            watchdog::onCriticalError(
                watchdog::CriticalErrorType::kOsError,
                "OS handler: MsgReceivePulse failed, process terminations can no longer be detected");
        }

        const ProcessID pid = static_cast<ProcessID>(pulse.value.sival_int);
        switch (pulse.code)
        {
            case kDeathPulseCode:
                handleProcessDeath(pid);
                break;
            case kStopPulseCode:
                return;
            default:
                break;
        }
    }
}

void QnxOsHandler::handleProcessDeath(ProcessID pid)
{
    std::int32_t wait_status = 0;
    auto result = os_.sys_wait.waitpid(pid, &wait_status, WNOHANG);
    while (!result.has_value() && result.error().GetOsDependentErrorCode() == EINTR)
    {
        result = os_.sys_wait.waitpid(pid, &wait_status, WNOHANG);
    }

    if (!result.has_value())
    {
        // ECHILD: not a child, so not started by the Launch Manager.
        if (result.error().GetOsDependentErrorCode() != ECHILD)
        {
            LM_LOG_ERROR() << "OS handler: waitpid for PID" << pid << "failed:" << result.error().ToString();
        }
        return;
    }
    if (result.value() != pid)
    {
        LM_LOG_ERROR() << "OS handler: PID" << pid << "has not terminated despite its death notification";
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

    listener_.onProcessTerminated(pid, wait_status);
}

bool QnxOsHandler::sendStopPulse()
{
    const auto sent = os_.channel.MsgSendPulse(connection_id_, kCallerPriority, kStopPulseCode, 0);
    if (!sent.has_value())
    {
        LM_LOG_ERROR() << "OS handler: MsgSendPulse failed:" << sent.error().ToString();
        return false;
    }
    return true;
}

}  // namespace score::mw::lifecycle::internal::osal
