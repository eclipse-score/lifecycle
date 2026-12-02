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

#include <chrono>
#include <cstdint>

#include "score/mw/launch_manager/alive_monitor/details/common/Observer.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ifappl/Checkpoint.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ifappl/DataStructures.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ifappl/MonitorIfDaemon.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ifexm/ObservableEvent.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ifexm/supervision_event.hpp"
#include "score/mw/launch_manager/common/identifier_hash.hpp"
#include "score/mw/launch_manager/common/log.hpp"

namespace score::mw::lifecycle::internal::saf::ifappl
{

MonitorIfDaemon::MonitorIfDaemon(
    CheckpointIpcServer& f_ipcServer_r,
    const char* f_interfaceName_p,
    std::shared_ptr<std::atomic<bool>> f_permanentlyFailed)
    : Observer<ifexm::ObservableEvent>(),
      interface_name_(f_interfaceName_p),
      ipcserver_(f_ipcServer_r),
      permanently_failed_(std::move(f_permanentlyFailed))
{
}

IdentifierHash MonitorIfDaemon::getIdentifier() const noexcept(true)
{
    return interface_name_;
}

void MonitorIfDaemon::updateData(const ifexm::ObservableEvent& f_observable_r) noexcept(true)
{
    switch (f_observable_r.event.eventType)
    {
        case score::mw::lifecycle::SupervisionEventType::kActivation:
            if (is_deactivate_request_)
            {
                is_process_restarted_ = true;
            }
            is_activate_request_ = true;
            is_deactivate_request_ = false;
            break;
        case score::mw::lifecycle::SupervisionEventType::kDeactivation:
            is_deactivate_request_ = true;
            break;
    }
}

void MonitorIfDaemon::checkForNewData(const std::chrono::nanoseconds f_syncTimestamp) noexcept(true)
{
    if ((is_activate_request_ == true) && (status_ == EInternalState::kInactive))
    {
        // Process was activated in the last cycle
        status_ = EInternalState::kActive;
    }

    switch (status_)
    {
        case EInternalState::kActive:
        {
            if (ipcserver_.hasOverflow())
            {
                handleOverflow();
                break;
            }

            const auto readingFromIpcSuccessful = readIpcUntil(f_syncTimestamp);
            if (!readingFromIpcSuccessful)
            {
                handleOverflow();
                break;
            }

            if (is_deactivate_request_)
            {
                // Process got deactivated in the last cycle
                status_ = EInternalState::kInactive;
                is_activate_request_ = false;
                is_deactivate_request_ = false;
            }
            break;
        }
        case EInternalState::kInactiveOverflow:
        {
            if (is_process_restarted_)
            {
                // Notify observers again about the overflow, when the process got restarted.
                // Shared memory is still broken, even after restart of the process.
                is_process_restarted_ = false;
                pushOverflowInfoToObservers();
            }
            break;
        }
        case EInternalState::kInactive:
        {
            // Nothing to do here, process is not running
            break;
        }
        default:
            // impossible to reach
            break;
    };
}

void MonitorIfDaemon::handleOverflow()
{
    LM_LOG_WARN() << "MonitorInterface: Potential data loss of checkpoint ring buffer occurred."
                  << "Instance:" << interface_name_;
    // Set before the data loss is reported, so that the flag is visible before any recovery request is sent and
    // therefore before the process can be restarted. The supervision handle then refuses further activations.
    permanently_failed_->store(true, std::memory_order_release);
    pushOverflowInfoToObservers();
    status_ = EInternalState::kInactiveOverflow;
}

bool MonitorIfDaemon::readIpcUntil(const std::chrono::nanoseconds f_syncTimestamp)
{
    using IpcResult = CheckpointIpcServer::EIpcPeekResult;
    std::uint32_t amountOfReceivedCheckpoints{0U};
    CheckpointBufferElement* elem_p{nullptr};
    IpcResult result{IpcResult::kOk};
    bool success{true};
    bool isRepeated{false};

    do
    {
        isRepeated = false;
        result = ipcserver_.peek(elem_p);

        // the ipc server guarantees that if the result is kOk the element is
        // valid.
        if ((result == IpcResult::kOk) && bool(elem_p) && (elem_p->timestamp <= f_syncTimestamp))
        {
            // Checkpoint belongs to this cycle, push it to observers
            Checkpoint checkpoint = Checkpoint{elem_p->timestamp};
            pushResultToObservers(checkpoint);
            ++amountOfReceivedCheckpoints;
            elem_p = nullptr;
            if (ipcserver_.pop())
            {
                isRepeated = true;
            }
            else
            {
                // Removing an element from the ipc channel failed
                // If this ever happens, the ipc channel is corrupted
                success = false;
            }
        }
        else if ((result == IpcResult::kOk) && bool(elem_p) && (elem_p->timestamp > f_syncTimestamp))
        {
            // Next checkpoint already belongs to next cycle, stop reading
            success = true;
        }
        else if (result == IpcResult::kNoDataToRead)
        {
            // No more data available for reading
            success = true;
        }
        else
        {
            // There was an error reading from the ipc channel
            // If this ever happens, the ipc channel is corrupted
            success = false;
        }
    } while (isRepeated);

    if (amountOfReceivedCheckpoints > 0U)
    {
        // LM_LOG_DEBUG() << "MonitorInterface: Amount of checkpoints in buffer:"
        //                << amountOfReceivedCheckpoints << "Instance" << interface_name_;
    }

    return success;
}

void MonitorIfDaemon::pushOverflowInfoToObservers()
{
    // Observers take a copy of the checkpoint
    Checkpoint checkpoint{std::chrono::nanoseconds{0}};

    pushResultToObservers(checkpoint);
}

}  // namespace score::mw::lifecycle::internal::saf::ifappl
