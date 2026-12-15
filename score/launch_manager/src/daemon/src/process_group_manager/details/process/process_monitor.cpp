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

#include "score/mw/launch_manager/process_group_manager/details/process/process_monitor.hpp"
#include "score/mw/launch_manager/common/identifier_hash.hpp"
#include "score/mw/launch_manager/common/log.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_event.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_task.hpp"
#include "score/mw/launch_manager/process_group_manager/details/local_recovery_action/ilocal_recovery_action.hpp"
#include "score/mw/launch_manager/process_group_manager/icomponent.hpp"
#include <score/assert.hpp>
#include <score/stop_token.hpp>
#include <functional>
#include <memory>

namespace score::mw::lifecycle::internal
{

ProcessMonitor::ProcessMonitor(IComponentEventPublisher& event_queue) : event_queue_(event_queue)
{
}

ProcessMonitor::~ProcessMonitor() = default;

void ProcessMonitor::doWork(ComponentTask&& task)
{
    auto run_task = [&]() {
        auto& component = task.component.get();

        switch (task.type)
        {
            case ComponentTaskType::kActivate:
                return component.activate(task.stop_token);
                break;
            case ComponentTaskType::kDeactivate:
                return component.deactivate(task.stop_token);
                break;
            case ComponentTaskType::kRecover:
                SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG(task.recovery_action != nullptr);
                return task.recovery_action->recover(task.stop_token, component);
                break;
        }
        SCORE_LANGUAGE_FUTURECPP_UNREACHABLE();
    };

    auto handle_success = [&]() {
        const IdentifierHash node_identifier = task.component.get().getIdentifier();
        bool push_res = true;

        switch (task.type)
        {
            case ComponentTaskType::kActivate:
                push_res = event_queue_.push(ActivationSuccessful{node_identifier});
                break;
            case ComponentTaskType::kDeactivate:
                push_res = event_queue_.push(DeactivationComplete{node_identifier});
                break;
            case ComponentTaskType::kRecover:
                push_res = event_queue_.push(ComponentRecoverySuccessful{node_identifier});
                break;
        }

        if (!push_res)
        {
            LM_LOG_ERROR() << "Failed to send success to event queue!";
        }
    };

    auto handle_failure = [&](IComponent::RequestResult error) {
        const IdentifierHash node_identifier = task.component.get().getIdentifier();

        switch (task.type)
        {
            case ComponentTaskType::kActivate:
                if (!event_queue_.push(ActivationFailed{node_identifier, error}))
                {
                    LM_LOG_ERROR() << "Failed to send activation failed event to event queue!";
                }
                break;
            case ComponentTaskType::kDeactivate:
                // TODO: Report a dedicated failure event once the graph can handle it. Until then, the
                //       deactivation is reported as complete, so that the graph's job accounting finishes.
                LM_LOG_ERROR() << "Deactivation of component" << node_identifier
                               << "failed, the resource may still be running";
                if (!event_queue_.push(DeactivationComplete{node_identifier}))
                {
                    LM_LOG_ERROR() << "Failed to send deactivation complete event to event queue!";
                }
                break;
            case ComponentTaskType::kRecover:
                // A recovery that failed because it was cancelled is not a recovery failure.
                if (task.stop_token.stop_requested())
                {
                    if (!event_queue_.push(JobSkipped{node_identifier}))
                    {
                        LM_LOG_ERROR() << "Failed to send job skipped event to event queue!";
                    }
                }
                else if (!event_queue_.push(ComponentRecoveryFailed{node_identifier, error}))
                {
                    LM_LOG_ERROR() << "Failed to send recovery failed event to event queue!";
                }
                break;
        }
    };

    if (task.stop_token.stop_requested())
    {
        if (!event_queue_.push(JobSkipped{task.component.get().getIdentifier()}))
        {
            LM_LOG_ERROR() << "Failed to send job skipped event to event queue!";
        }
        return;
    }

    const IComponent::RequestResult result = run_task();

    switch (result)
    {
        case IComponent::RequestResult::kSuccess:
            handle_success();
            break;
        case IComponent::RequestResult::kTimeout:
        case IComponent::RequestResult::kFailure:
            handle_failure(result);
            break;
    }
}

void ProcessMonitor::terminated(IComponent& component, const Handle& terminated, int32_t status)
{
    bool push_res = true;
    switch (component.tryHandleTermination(terminated, status))
    {
        case IComponent::TerminationResult::kFailure:
            push_res = event_queue_.push(UnexpectedTermination{component.getIdentifier()});
            break;
        case IComponent::TerminationResult::kIgnore:
            break;
    }

    if (!push_res)
    {
        LM_LOG_ERROR() << "Failed to push terminated result to event queue!";
    }
}

}  // namespace score::mw::lifecycle::internal
