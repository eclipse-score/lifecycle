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
#include "score/mw/launch_manager/common/log.hpp"
#include "score/mw/launch_manager/configuration/component_config.hpp"
#include "score/mw/launch_manager/configuration/config.hpp"
#include "score/mw/launch_manager/configuration/watchdog_config.hpp"
#include "score/mw/launch_manager/osal/wait_for_file.hpp"
#include "score/mw/launch_manager/process_group_manager/details/completion_slot.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_event.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_event_queue.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_task.hpp"
#include "score/mw/launch_manager/process_group_manager/details/graph.hpp"
#include "score/mw/launch_manager/process_group_manager/details/os_handler.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process_handling.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process_monitor.hpp"
#include "score/mw/launch_manager/process_group_manager/details/safe_process_map.hpp"
#include "score/mw/launch_manager/process_group_manager/iprocess.hpp"
#include "score/mw/launch_manager/process_group_manager/irun_target_control.hpp"
#include "score/mw/launch_manager/recovery_client/irecovery_client.h"
#include "score/mw/launch_manager/watchdog/IWatchdogIf.hpp"
#include "score/mw/lifecycle/execution_error.h"
#include "score/mw/lifecycle/run_target_activation_source.hpp"
#include "score/result/error.h"
#include "score/result/result.h"
#include <score/assert.hpp>
#include <stdint.h>
#include <atomic>
#include <chrono>
#include <csignal>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace score::mw::lifecycle::internal
{

/// @brief Set by SIGTERM or cancel() to end the main loop in run().
static std::atomic_bool em_cancelled{false};

/// @brief SIGTERM handler that ends the main loop.
static void my_signal_handler(int)
{
    em_cancelled.store(true);
}

void ProcessGroupManager::cancel()
{
    my_signal_handler(SIGTERM);
}

// codeql[cpp/number-of-parameters-per-function] Dismiss: All parameters required for dependency injection, and building them into a parameter struct would add unnecessary indirection without helping visibility.
ProcessGroupManager::ProcessGroupManager(
    configuration::GraphConfig&& config,
    std::unique_ptr<saf::daemon::IAliveMonitor> alive_monitor,
    std::shared_ptr<IRecoveryClient> recovery_client,
    std::unique_ptr<score::mw::lifecycle::internal::watchdog::IWatchdogIf> watchdog,
    std::optional<configuration::WatchdogConfig>&& watchdog_config,
    std::unique_ptr<osal::IProcess> process_interface)
    : configuration_(std::move(config)),
      watchdog_config_(watchdog_config),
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
    // setup signal handler
    em_cancelled.store(false);
    struct sigaction action;

    action.sa_handler = my_signal_handler;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;
    sigaction(SIGALRM, &action, NULL);
    sigaction(SIGHUP, &action, NULL);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGIO, &action, NULL);
    sigaction(SIGPROF, &action, NULL);
    sigaction(SIGQUIT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGUSR1, &action, NULL);
    sigaction(SIGUSR2, &action, NULL);
    sigaction(SIGVTALRM, &action, NULL);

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

    createProcessComponentsObjects(total_processes);

    if (!initializeProcessGroups())
    {
        return false;
    }

    alive_monitor_->startMonitoring();

    // Watchdog config may not be available if no watchdog is configured
    if (watchdog_config_.has_value())
    {
        if (!watchdog_->init(std::move(watchdog_config_).value(), score::mw::lifecycle::internal::kMainLoopCycleTimeNs))
        {
            LM_LOG_ERROR() << "Watchdog initialization failed";
            return false;
        }
        if (!watchdog_->enable())
        {
            LM_LOG_ERROR() << "Watchdog enable failed";
            return false;
        }
    }

    return true;
}

void ProcessGroupManager::deinitialize()
{
    // ucm_polling_thread_.stopPolling();
    if (watchdog_)
    {
        watchdog_->disable();
    }

    pending_activation_queue_.stop();

    if (event_queue_)
    {
        event_queue_->stop();
    }
    os_handler_.reset();
    if (alive_monitor_)
    {
        alive_monitor_->stopMonitoring();
    }

    // Join the worker threads before destroying the process groups: a worker may
    // still be (de)activating a Component owned by a graph, so tearing the
    // graphs down first would be a use-after-free.
    thread_pool_.reset();
    worker_jobs_.reset();

    graph_.reset();
    process_map_.reset();
    process_monitor_.reset();
}

bool ProcessGroupManager::initializeProcessGroups()
{
    graph_ = std::make_shared<Graph>(
        // size is +2 for fallback + off
        configuration_.components_.size() + configuration_.run_targets_.size() + 2,
        configuration_,
        worker_jobs_,
        ProcessHandling{
            process_interface_.get(), process_map_, &file_waiter_, alive_monitor_->getSupervisionFactory()});

    graph_->registerUnrecoverableFailureCallback([this]() noexcept { enterUnrecoverableState(); });

    LM_LOG_DEBUG() << "Graph initialized successfully";
    return true;
}

void ProcessGroupManager::enterUnrecoverableState() noexcept
{
    LM_LOG_FATAL() << "Launch Manager encountered unrecoverable problem, triggering watchdog reset.";
    watchdog_->fireWatchdogReaction();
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
    bool overflow_logged = false;

    if (result)
    {
        while (!em_cancelled.load())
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

            if (event_queue_->getOverflow() && !overflow_logged)
            {
                LM_LOG_FATAL() << "ComponentEventQueue overflow - one or more events were lost";
                overflow_logged = true;
                watchdog_->fireWatchdogReaction();
            }

            if (graph_)
            {
                processGroupHandler(*graph_);
            }

            watchdog_->serviceWatchdog();
        }
        LM_LOG_INFO() << "ProcessGroupManager::run() - received SIGTERM, exiting";
    }

    allProcessGroupsOff();

    return result;
}

void ProcessGroupManager::processComponentEvents()
{
    SCORE_LANGUAGE_FUTURECPP_ASSERT_MESSAGE(bool(graph_), "Graph not initialized");

    while (auto event = event_queue_->getNextEvent())
    {
        if (auto* get_active_run_target = std::get_if<GetActiveRunTarget>(&*event))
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

void ProcessGroupManager::allProcessGroupsOff()
{
    SCORE_LANGUAGE_FUTURECPP_ASSERT_MESSAGE(bool(graph_), "Graph not initialized");

    // Handles the events that arrived while waiting for the transitions during shutdown.
    // SupervisionFailure is intentionally ignored here so recovery transitions do not
    // fight the forced transition to Off.
    auto drainShutdownEvents = [this]() {
        constexpr std::chrono::milliseconds kMaxSleepInterval{10};

        static_cast<void>(event_queue_->waitForEvents(kMaxSleepInterval));
        while (auto event = event_queue_->getNextEvent())
        {
            if (std::holds_alternative<SupervisionFailure>(*event))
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
    };

    clearQueuedActivations("shutdown");

    bool off_fails{false};

    // First, check if we're already transitioning to Off - if so, no need to cancel
    if (!graph_->isTransitioningToOff())
    {
        LM_LOG_DEBUG() << "Cancel transition";
        graph_->cancel();

        LM_LOG_DEBUG() << "Wait for transition cancellation";
        while (graph_->getState() == GraphState::kAborting)
        {
            drainShutdownEvents();
        }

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
        thread_pool_.reset();
    }

    if (event_queue_)
    {
        event_queue_->stop();  // prevent more requests coming in
        while (auto event = event_queue_->getNextEvent())
        {
            unblockRequests(*event, ExecErrc::kShuttingDown);
        }
    }
}

void ProcessGroupManager::processGroupHandler(Graph& pg)
{
    static const IdentifierHash fallback_run_target_id{Graph::recovery_state_name};
    // check to see if there is a state change request to process
    // If current pg not in transition and there is a pending request state
    // start the transition, produce immediate response if that fails.
    GraphState graph_state = pg.getState();

    if (GraphState::kSuccess == graph_state || GraphState::kUndefinedState == graph_state)
    {
        // Check for a failed fallback_run_target transition before draining the state manager
        // queue. A queued request would otherwise start a new transition that moves the graph
        // out of kUndefinedState, silently bypassing the watchdog reset.
        //
        // getRequestedRunTarget() is not reset on transition failure, so finding
        // fallback_run_target in kUndefinedState means the fallback itself failed — unless a
        // forced request cancelled the transition. A forced request stores its target via
        // setPendingState() before calling cancel(), so a non-empty getPendingTransition()
        // unambiguously identifies that case. Standard queued requests never call setPendingState()
        // during an ongoing transition and therefore do not suppress the watchdog reset.
        const bool fallback_cancelled_by_forced_request = pg.getPendingTransition().run_target != IdentifierHash("");
        if (GraphState::kUndefinedState == graph_state &&
            pg.getRequestedRunTarget() == fallback_run_target_id &&
            !fallback_cancelled_by_forced_request)
        {
            LM_LOG_FATAL() << "Unable to activate " << Graph::recovery_state_name << ".";
            enterUnrecoverableState();
            return;
        }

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
            // to communicate an error. If the transition fails, the graph will re-enter kUndefinedState
            // and the watchdog reaction will be triggered on the next iteration.
            pg.setRequestStartTime();
            const bool started = pg.startTransition(fallback_run_target_id, RunTargetActivationSource::kRecoveryAction);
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

}  // namespace score::mw::lifecycle::internal
