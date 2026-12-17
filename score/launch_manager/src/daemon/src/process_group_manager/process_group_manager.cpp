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

#include "score/mw/launch_manager/process_group_manager/process_group_manager.hpp"
#include "score/mw/launch_manager/alive_monitor/IAliveMonitor.hpp"
#include "score/mw/launch_manager/common/concurrency/concurrency_error_domain.hpp"
#include "score/mw/launch_manager/common/concurrency/thread_pool.hpp"
#include "score/mw/launch_manager/common/constants.hpp"
#include "score/mw/launch_manager/common/identifier_hash.hpp"
#include "score/mw/launch_manager/common/kernel_trace.hpp"
#include "score/mw/launch_manager/common/log.hpp"
#include "score/mw/launch_manager/configuration/component_config.hpp"
#include "score/mw/launch_manager/configuration/config.hpp"
#include "score/mw/launch_manager/osal/wait_for_file.hpp"
#include "score/mw/launch_manager/process_group_manager/details/completion_slot.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_event.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_event_queue.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_task.hpp"
#include "score/mw/launch_manager/process_group_manager/details/graph.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/iprocess.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/os_handler.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/process_handling.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/process_monitor.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/safe_process_map.hpp"
#include "score/mw/launch_manager/process_group_manager/irun_target_control.hpp"
#include "score/mw/launch_manager/recovery_client/irecovery_client.h"
#include "score/mw/launch_manager/watchdog/critical_error.hpp"
#include "score/mw/lifecycle/execution_error.h"
#include "score/mw/lifecycle/run_target_activation_source.hpp"
#include "score/result/error.h"
#include "score/result/result.h"
#include <score/assert.hpp>
#include <stdint.h>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace score::mw::lifecycle::internal
{

void ProcessGroupManager::cancel()
{
    if (event_queue_)
    {
        static_cast<void>(event_queue_->requestShutdown());
    }
}

// codeql[cpp/number-of-parameters-per-function] Dismiss: All parameters required for dependency injection, and building them into a parameter struct would add unnecessary indirection without helping visibility.
ProcessGroupManager::ProcessGroupManager(
    configuration::GraphConfig&& config,
    std::unique_ptr<saf::daemon::IAliveMonitor> alive_monitor,
    std::shared_ptr<IRecoveryClient> recovery_client,
    std::unique_ptr<score::mw::lifecycle::watchdog::IWatchdog> watchdog,
    std::unique_ptr<osal::IProcess> process_interface)
    : configuration_(std::move(config)),
      process_interface_(std::move(process_interface)),
      file_waiter_(),
      process_map_(nullptr),
      thread_pool_(nullptr),
      worker_jobs_(nullptr),
      alive_monitor_(std::move(alive_monitor)),
      recovery_client_(recovery_client),
      watchdog_(std::move(watchdog))
{
    SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG(alive_monitor_ != nullptr);
    SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG(recovery_client_ != nullptr);
    SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG(watchdog_ != nullptr);
    SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG(process_interface_ != nullptr);
}

bool ProcessGroupManager::initialize()
{
    shutdown_requested_ = false;
    fast_shutdown_requested_ = false;

    const std::size_t total_processes = configuration_.components_.size();

    if (total_processes > static_cast<uint32_t>(ProcessLimits::kMaxProcesses))
    {
        LM_LOG_ERROR() << "Too many processes";
        return false;
    }

    if (recovery_client_ == nullptr)
    {
        LM_LOG_ERROR() << "Recovery client is null";
        return false;
    }

    if (alive_monitor_ == nullptr || !alive_monitor_->init())
    {
        LM_LOG_ERROR() << "Alive monitor initialization failed";
        return false;
    }

    tracePoint("lm:create_process_components_begin");
    createProcessComponentsObjects(total_processes);
    tracePoint("lm:create_process_components_end");

    if (!initializeProcessGroups())
    {
        return false;
    }

    alive_monitor_->startMonitoring();

    if (!watchdog_->init())
    {
        LM_LOG_ERROR() << "Watchdog initialization failed";
        return false;
    }

    return true;
}

void ProcessGroupManager::deinitialize()
{
    watchdog_->deinit();

    pending_activation_queue_.stop();

    if (event_queue_)
    {
        event_queue_->stop();
    }
    if (alive_monitor_)
    {
        alive_monitor_->stopMonitoring();
    }

    // Join the worker threads before destroying the process groups: a worker may
    // still be (de)activating a Component owned by a graph, so tearing the
    // graphs down first would be a use-after-free.
    thread_pool_.reset();
    worker_jobs_.reset();
    os_handler_.reset();

    graph_.reset();
    process_map_.reset();
    process_monitor_.reset();
}

bool ProcessGroupManager::initializeProcessGroups()
{
    tracePoint("lm:create_graph_begin");
    graph_ = std::make_shared<Graph>(
        // size is +2 for fallback + off
        configuration_.components_.size() + configuration_.run_targets_.size() + 2,
        configuration_,
        worker_jobs_,
        ProcessHandling{
            process_interface_.get(), process_map_, &file_waiter_, alive_monitor_->getSupervisionFactory()});
    tracePoint("lm:create_graph_end");

    LM_LOG_DEBUG() << "Graph initialized successfully";
    return true;
}

void ProcessGroupManager::createProcessComponentsObjects(std::size_t total_processes)
{
    LM_LOG_DEBUG() << "Creating component event queue...";
    event_queue_ = std::make_unique<ComponentEventQueue>(total_processes);

    recovery_client_->setRecoveryRequestCallback(
        [this](const IdentifierHash& process_identifier, std::chrono::nanoseconds failure_timestamp) {
            static_cast<void>(event_queue_->push(SupervisionFailure{process_identifier, failure_timestamp}));
        });

    LM_LOG_DEBUG() << "Creating process monitor...";
    process_monitor_ = std::make_unique<ProcessMonitor>(*event_queue_);

    LM_LOG_DEBUG() << "Creating Safe Process Map with" << total_processes << "entries";
    process_map_ = std::make_shared<SafeProcessMap>(total_processes, *process_monitor_);

    LM_LOG_DEBUG() << "Creating OS handler...";
    os_handler_ = std::make_unique<OsHandler>(*process_map_);

    LM_LOG_DEBUG() << "Creating job queue with capacity" << static_cast<std::size_t>(ProcessLimits::kMaxProcesses);
    worker_jobs_ = std::make_shared<WorkerQueue>();

    LM_LOG_DEBUG() << "Creating worker threads...";
    thread_pool_ = std::make_unique<ThreadPool<ComponentTask>>(
        worker_jobs_, static_cast<uint32_t>(ProcessLimits::kNumWorkerThreads), *process_monitor_);
}

bool ProcessGroupManager::run()
{
    LM_LOG_DEBUG() << "run() at" << TIMESTAMP_MS();

    bool result = startInitialTransition();

    if (result)
    {
        while (true)
        {
            // Wait for something to happen...
            // The wait is kept below the minimum watchdog timeout so that the wait plus per-iteration
            // processing stays within budget for servicing the watchdog each cycle.

            // Wait for a graph-relevant event (activation/deactivation completion or
            // unexpected termination). All Graph state mutations happen here, on the main thread.
            if (event_queue_->waitForEvents(
                    std::chrono::milliseconds(score::mw::lifecycle::internal::kMainLoopCycleTimeMs)))
            {
                processComponentEvents();
            }

            // Checked before the shutdown request: a lost event can keep the shutdown from completing.
            if (event_queue_->getOverflow())
            {
                watchdog::onCriticalError(
                    watchdog::CriticalErrorType::kQueueOverflow,
                    "ComponentEventQueue overflow - one or more events were lost");
            }

            if (shutdown_requested_)
            {
                break;
            }

            if (graph_)
            {
                processGroupHandler(*graph_);
            }

            watchdog_->serviceWatchdog();
        }
        if (result)
        {
            // Two literals instead of a conditional: mw::log deprecates logging a plain character pointer.
            if (fast_shutdown_requested_)
            {
                LM_LOG_INFO() << "ProcessGroupManager::run() - fast shutdown requested, exiting";
            }
            else
            {
                LM_LOG_INFO() << "ProcessGroupManager::run() - shutdown requested, exiting";
            }
        }
    }

    if (fast_shutdown_requested_)
    {
        leaveAllProcessesRunning();
    }
    else
    {
        allProcessGroupsOff();
    }

    return result;
}

void ProcessGroupManager::processComponentEvents()
{
    SCORE_LANGUAGE_FUTURECPP_ASSERT_MESSAGE(bool(graph_), "Graph not initialized");

    while (auto event = event_queue_->getNextEvent())
    {
        if (std::holds_alternative<ShutdownRequested>(*event))
        {
            // The events still queued are handled by allProcessGroupsOff().
            shutdown_requested_ = true;
            return;
        }
        else if (std::holds_alternative<FastShutdownRequested>(*event))
        {
            // The events still queued are handled by leaveAllProcessesRunning().
            shutdown_requested_ = true;
            fast_shutdown_requested_ = true;
            return;
        }
        else if (auto* get_active_run_target = std::get_if<GetActiveRunTarget>(&*event))
        {
            handleGetActiveRunTarget(get_active_run_target);
        }
        else if (auto* set_requested_run_target = std::get_if<SetRequestedRunTarget>(&*event))
        {
            handleSetRequestedRunTarget(set_requested_run_target);
        }
        else
        {
            graph_->handleComponentEvent(*event);
        }
    }
}

bool ProcessGroupManager::startInitialTransition()
{
    SCORE_LANGUAGE_FUTURECPP_ASSERT_MESSAGE(bool(graph_), "Graph not initialized");
    graph_->startInitialTransition(IdentifierHash{configuration_.initial_run_target_});
    return true;
}

void ProcessGroupManager::drainShutdownEvents()
{
    // SupervisionFailure is intentionally ignored here so recovery transitions do not
    // fight the forced transition to Off. A shutdown request is ignored, the shutdown is already ongoing.
    constexpr std::chrono::milliseconds kMaxSleepInterval{10};

    static_cast<void>(event_queue_->waitForEvents(kMaxSleepInterval));
    while (auto event = event_queue_->getNextEvent())
    {
        if (std::holds_alternative<SupervisionFailure>(*event) || std::holds_alternative<ShutdownRequested>(*event) ||
            std::holds_alternative<FastShutdownRequested>(*event))
        {
            continue;
        }
        // We need to complete any slots here to prevent them causing a hang
        else if (unblockRequests(*event, ExecErrc::kShuttingDown))
        {
        }
        else
        {
            graph_->handleComponentEvent(*event);
        }
    }

    watchdog_->serviceWatchdog();
}

void ProcessGroupManager::cancelOngoingTransition()
{
    LM_LOG_DEBUG() << "Cancel transition";
    graph_->cancel();

    LM_LOG_DEBUG() << "Wait for transition cancellation";
    while (graph_->getState() == GraphState::kAborting)
    {
        drainShutdownEvents();
    }
}

void ProcessGroupManager::stopAcceptingRequests()
{
    if (event_queue_)
    {
        event_queue_->stop();  // prevent more requests coming in
        while (auto event = event_queue_->getNextEvent())
        {
            unblockRequests(*event, ExecErrc::kShuttingDown);
        }
    }
}

void ProcessGroupManager::allProcessGroupsOff()
{
    SCORE_LANGUAGE_FUTURECPP_ASSERT_MESSAGE(bool(graph_), "Graph not initialized");

    clearQueuedActivations("shutdown");

    bool off_fails{false};

    // First, check if we're already transitioning to Off - if so, no need to cancel
    if (!graph_->isTransitioningToOff())
    {
        cancelOngoingTransition();

        LM_LOG_DEBUG() << "Start transitioning to Off Run Target";
        off_fails = !graph_->startTransitionToOffState();
    }
    else
    {
        LM_LOG_DEBUG() << "Already transitioning to Off Run Target, skipping cancellation";
    }

    LM_LOG_DEBUG() << "Wait for transition completion";
    // The transition to Off is bounded by its own transition timeout, like any other Run Target.
    while (!off_fails && (graph_->getState() == GraphState::kInTransition))
    {
        drainShutdownEvents();
        static_cast<void>(graph_->cancelTransitionIfTimedOut(std::chrono::steady_clock::now()));
    }

    if (off_fails || (graph_->getState() != GraphState::kSuccess))
    {
        // Last resort: force-kill whatever is left and tear down the worker pool
        // so shutdown can still proceed.
        LM_LOG_ERROR() << "NOTE: Transition to Off Run Target did not complete";
        thread_pool_->stop();
        graph_->forceKillProcesses();
    }

    stopAcceptingRequests();
}

void ProcessGroupManager::leaveAllProcessesRunning()
{
    SCORE_LANGUAGE_FUTURECPP_ASSERT_MESSAGE(bool(graph_), "Graph not initialized");

    clearQueuedActivations("fast shutdown");

    // No process is stopped, also not one whose activation is cancelled now. Ongoing deactivations stop waiting for
    // their processes, so the cancellation does not wait for any process.
    graph_->keepProcessesRunningWhenCancelled();
    cancelOngoingTransition();

    LM_LOG_INFO() << "Fast shutdown: all started processes are left running";
    stopAcceptingRequests();
}

void ProcessGroupManager::processGroupHandler(Graph& pg)
{
    // check to see if there is a state change request to process
    // If current pg not in transition and there is a pending request state
    // start the transition, produce immediate response if that fails.
    GraphState graph_state = pg.getState();

    if (GraphState::kSuccess == graph_state || GraphState::kUndefinedState == graph_state)
    {
        RunTargetActivationSource last_source = pg.getPendingTransition().source;
        const bool busy = isActivationBusy();
        IdentifierHash last_state = pg.setPendingState(IdentifierHash(""));

        if (!busy)
        {
            // The previous transition finished and nothing newer was requested: take the next queued request,
            // skipping any that would not change the active Run Target.
            while (const std::optional<IdentifierHash> next = pending_activation_queue_.tryPop())
            {
                if (next.value() != pg.getRequestedRunTarget())
                {
                    last_state = next.value();
                    last_source = RunTargetActivationSource::kStateManagerRequest;
                    pg.setRequestStartTime();
                    break;
                }
            }
        }

        if ((last_state != IdentifierHash("")) &&
            ((last_state != pg.getRequestedRunTarget()) || (GraphState::kUndefinedState == graph_state)))
        {
            LM_LOG_DEBUG() << "Start transition to" << last_state;

            // Already rejected via isValidRunTarget() in processStateTransition() (#541) if invalid.
            const bool started = pg.startTransition(last_state, last_source);
            SCORE_LANGUAGE_FUTURECPP_ASSERT_MESSAGE(
                started, "pending Run Target was not rejected by isValidRunTarget()");
        }

        if (GraphState::kUndefinedState == pg.getState())
        {
            // At the moment graph is not running...
            // i.e. it is not in kInTransition or kAborting state
            //
            // In short, graph is in an error state (kUndefinedState)
            // and there is no valid request from outside, to change this situation...
            //
            // We will try to perform recovery action

            // req-id: comp_req__launch_man__ra_log
            LM_LOG_WARN() << "Problem discovered, activating recovery state:" << Graph::recovery_state_name;

            // No point checking errors here: nobody requested this transition, so there is nowhere
            // to communicate an error. If the transition fails, the unrecoverable failure callback
            // registered with the graph fires immediately at the point of detection.
            pg.setRequestStartTime();
            const bool started =
                pg.startTransition(Graph::fallback_run_target_id, RunTargetActivationSource::kRecoveryAction);
            SCORE_LANGUAGE_FUTURECPP_ASSERT_MESSAGE(started, "fallback Run Target node missing");
        }
    }
    else if (GraphState::kInTransition == graph_state)
    {
        static_cast<void>(pg.cancelTransitionIfTimedOut(std::chrono::steady_clock::now()));
    }
}

void ProcessGroupManager::handleGetActiveRunTarget(GetActiveRunTarget* event) const noexcept
{
    Result<IdentifierHash> result;

    switch (graph_->getState())
    {
        case GraphState::kSuccess:
        case GraphState::kComponentRecovery:
            // The Run Target stays active while one of its components is being recovered.
            result = graph_->getRequestedRunTarget();
            break;
        case GraphState::kAborting:
        case GraphState::kInTransition:
        case GraphState::kUndefinedState:
            result = score::MakeUnexpected(ExecErrc::kActivationInProgress);
            break;
    }

    if (event->completion != nullptr)
    {
        event->completion->complete(result);
    }
}

Result<IdentifierHash> ProcessGroupManager::getActiveRunTarget() const noexcept
{
    if (!event_queue_)
    {
        return score::MakeUnexpected(ExecErrc::kShuttingDown);
    }

    CompletionSlot<Result<IdentifierHash>> slot;

    const bool push_result = event_queue_->push(GetActiveRunTarget{&slot});
    if (!push_result)
    {
        if (!event_queue_->getOverflow())
        {
            return score::MakeUnexpected(ExecErrc::kShuttingDown);
        }
        return score::MakeUnexpected(ExecErrc::kFailed);
    }

    return slot.wait();
}

bool ProcessGroupManager::isActivationBusy() const noexcept
{
    // A forced request may have set a pending Run Target that the main loop has not started yet.
    return (graph_->getState() != GraphState::kSuccess) ||
           (graph_->getPendingTransition().run_target != IdentifierHash(""));
}

void ProcessGroupManager::clearQueuedActivations(std::string_view reason) noexcept
{
    while (const std::optional<IdentifierHash> dropped = pending_activation_queue_.tryPop())
    {
        LM_LOG_WARN() << "Dropping queued activation of Run Target" << dropped.value() << "due to" << reason;
    }
}

void ProcessGroupManager::handleSetRequestedRunTarget(SetRequestedRunTarget* event) noexcept
{
    GraphState graph_state = graph_->getState();
    Result<void> response = {};

    if (!graph_->isValidRunTarget(event->run_target))
    {
        // Reject before this can reach Graph::startTransition() with no matching node (#541).
        response = score::MakeUnexpected(ExecErrc::kRunTargetDoesntExist);
    }
    else if (!event->forced && isActivationBusy())
    {
        const auto push_result = pending_activation_queue_.push(event->run_target);
        if (!push_result.has_value())
        {
            const auto error = push_result.error();
            if (error == ConcurrencyErrc::kOverflow)
            {
                response = score::MakeUnexpected(ExecErrc::kRequestQueueIsFull);
            }
            else
            {
                response = score::MakeUnexpected(ExecErrc::kFailed);
            }
        }
    }
    else
    {
        const IdentifierHash old_state = graph_->getRequestedRunTarget();

        if (event->forced)
        {
            clearQueuedActivations("forced activation");
        }

        if (graph_state == GraphState::kInTransition)
        {
            if (old_state != event->run_target)
            {
                (void)graph_->setPendingState(event->run_target);
                // get state transition start time stamp
                graph_->setRequestStartTime();
                graph_->cancel();
            }
            else
            {
                response = score::MakeUnexpected(ExecErrc::kInTransitionToSameState);
            }
        }
        else if (graph_state == GraphState::kComponentRecovery)
        {
            if (old_state != event->run_target)
            {
                // Stop the ongoing component recoveries; the pending Run Target is started once they have finished.
                (void)graph_->setPendingState(event->run_target);
                graph_->setRequestStartTime();
                graph_->cancel();
            }
            else
            {
                response = score::MakeUnexpected(ExecErrc::kAlreadyInState);
            }
        }
        else if (graph_state == GraphState::kSuccess && old_state == event->run_target)
        {
            response = score::MakeUnexpected(ExecErrc::kAlreadyInState);
        }
        else
        {
            (void)graph_->setPendingState(event->run_target);
            // get state transition start time stamp
            graph_->setRequestStartTime();
        }
    }

    if (event->completion != nullptr)
    {
        event->completion->complete(response);
    }
}

bool ProcessGroupManager::unblockRequests(const ComponentEvent& event, ExecErrc reason) noexcept
{
    if (std::holds_alternative<GetActiveRunTarget>(event) || std::holds_alternative<SetRequestedRunTarget>(event))
    {
        if (graph_)
        {
            graph_->unblockComponentEvent(event, reason);
        }
        return true;
    }
    return false;
}

Result<void> ProcessGroupManager::setRequestedRunTarget(IdentifierHash run_target, bool force) noexcept
{
    if (!event_queue_)
    {
        return score::MakeUnexpected(ExecErrc::kShuttingDown);
    }

    CompletionSlot<Result<void>> slot;

    const bool push_result = event_queue_->push(SetRequestedRunTarget{run_target, &slot, force});
    if (!push_result)
    {
        if (!event_queue_->getOverflow())
        {
            return score::MakeUnexpected(ExecErrc::kShuttingDown);
        }
        return score::MakeUnexpected(ExecErrc::kFailed);
    }

    return slot.wait();
}

void ProcessGroupManager::registerActiveRunTargetCallback(ActivationCallbackT callback) noexcept
{
    graph_->registerActiveRunTargetCallback(callback);
}

score::Result<void> ProcessGroupManager::requestShutdown() noexcept
{
    cancel();
    // Only the first shutdown request counts. A regular request after it has no effect, but the requester must know
    // that the processes are not stopped if that first request was a fast shutdown.
    if (event_queue_ && event_queue_->isFastShutdownRequested())
    {
        return score::MakeUnexpected(ExecErrc::kShuttingDown);
    }
    return {};
}

score::Result<void> ProcessGroupManager::requestFastShutdown() noexcept
{
    if (!event_queue_ || !event_queue_->requestFastShutdown())
    {
        return score::MakeUnexpected(ExecErrc::kShuttingDown);
    }
    return {};
}

}  // namespace score::mw::lifecycle::internal
