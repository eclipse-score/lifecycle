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

#include <stdint.h>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "score/mw/launch_manager/common/concurrency/concurrency_error_domain.hpp"
#include "score/mw/launch_manager/common/concurrency/mpmc_concurrent_queue.hpp"
#include "score/mw/launch_manager/common/constants.hpp"
#include "score/mw/launch_manager/common/identifier_hash.hpp"
#include "score/mw/launch_manager/common/kernel_trace.hpp"
#include "score/mw/launch_manager/common/log.hpp"
#include "score/mw/launch_manager/configuration/component_config.hpp"
#include "score/mw/launch_manager/configuration/config.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_event.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_factory.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_of.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_task.hpp"
#include "score/mw/launch_manager/process_group_manager/details/dependency_graph.hpp"
#include "score/mw/launch_manager/process_group_manager/details/global_recovery_action/iglobal_recovery_action.hpp"
#include "score/mw/launch_manager/process_group_manager/details/graph.hpp"
#include "score/mw/launch_manager/process_group_manager/details/local_recovery_action/ilocal_recovery_action.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/process_handling.hpp"
#include "score/mw/launch_manager/process_group_manager/details/switch_run_target_recovery_action/switch_run_target_recovery_action.hpp"
#include "score/mw/launch_manager/process_group_manager/details/transition.hpp"
#include "score/mw/launch_manager/process_group_manager/icomponent.hpp"
#include "score/mw/launch_manager/process_group_manager/irun_target_control.hpp"
#include "score/mw/launch_manager/process_group_manager/run_target.hpp"
#include "score/mw/launch_manager/watchdog/critical_error.hpp"
#include "score/mw/lifecycle/execution_error.h"
#include "score/mw/lifecycle/run_target_activation_source.hpp"
#include "score/result/error.h"
#include "score/result/result.h"
#include <score/stop_token.hpp>

#include "score/assert.hpp"

namespace score::mw::lifecycle::internal
{

namespace
{

/// @brief States in which the graph dispatches jobs to the worker pool. All jobs share the graph's stop source,
///        so that the jobs still in flight can be stopped when the graph leaves the state.
bool dispatchesJobs(const GraphState state)
{
    return state == GraphState::kInTransition || state == GraphState::kComponentRecovery;
}

/// @brief Adds the nodes and dependencies for all components and Run Targets of the configuration.
/// @param graph The dependency graph to populate.
/// @param config The configuration containing components and Run Targets.
/// @param process_handling The interfaces used to start, stop and report on the OS processes.
/// @param off_state_transition_timeout Set to the transition timeout of the Off Run Target.
void CreateDependencyGraph(
    DependencyGraph<IdentifierHash, Graph::Node>& graph,
    configuration::GraphConfig& config,
    ProcessHandling process_handling,
    std::chrono::milliseconds& off_state_transition_timeout)
{
    // dependencies can only be wired up once every node exists, so collect
    // them while creating the nodes
    std::vector<std::pair<IdentifierHash, std::vector<std::string>>> pending_dependencies;
    pending_dependencies.reserve(graph.capacity());

    const ComponentFactory factory{
        *process_handling.process_interface_,
        *process_handling.process_map_,
        *process_handling.file_waiter_,
        process_handling.supervision_factory};

    // add all comps
    for (auto& component_config : config.components_)
    {
        const auto name = component_config.name;
        auto depends_on = std::move(component_config.component_properties.depends_on);

        Result<std::unique_ptr<Component>> component =
            factory.create(std::make_shared<configuration::ComponentConfig>(std::move(component_config)));
        SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE(component.has_value(), "Failed to create component");
        const auto index = graph.try_emplace(
            IdentifierHash{name}, std::in_place_type<std::unique_ptr<Component>>, std::move(component).value());

        LM_LOG_DEBUG() << "Creating component node:" << name;
        pending_dependencies.emplace_back(index, std::move(depends_on));
    }

    // add all rts
    bool off_rt_defined = false;
    for (auto& run_target : config.run_targets_)
    {
        const auto index = graph.try_emplace(
            IdentifierHash{run_target.name},
            std::in_place_type<RunTarget>,
            IdentifierHash{run_target.name},
            std::chrono::milliseconds{run_target.transition_timeout_ms},
            RecoveryAction{std::make_shared<const SwitchRunTargetRecoveryAction>(
                IdentifierHash{run_target.recovery_action.run_target})});
        LM_LOG_DEBUG() << "Creating Run Target node:" << run_target.name << "at index" << index;

        if (run_target.name == Graph::off_state_name)
        {
            off_rt_defined = true;
            off_state_transition_timeout = std::chrono::milliseconds(run_target.transition_timeout_ms);
        }
        pending_dependencies.emplace_back(index, std::move(run_target.depends_on));
    }

    // handle the off target
    if (!off_rt_defined)
    {
        graph.try_emplace(
            IdentifierHash{Graph::off_state_name},
            std::in_place_type<RunTarget>,
            IdentifierHash{Graph::off_state_name},
            internal::kDefaultOffStateTransitionTimeout);
        off_state_transition_timeout = internal::kDefaultOffStateTransitionTimeout;
    }

    // handle the fallback target
    const auto fallback_index = graph.try_emplace(
        IdentifierHash{Graph::recovery_state_name},
        std::in_place_type<RunTarget>,
        IdentifierHash{Graph::recovery_state_name},
        std::chrono::milliseconds{config.fallback_run_target_.transition_timeout_ms});
    pending_dependencies.emplace_back(fallback_index, config.fallback_run_target_.depends_on);

    // wire up deps
    for (const auto& [node_identifier, dependencies] : pending_dependencies)
    {
        for (const auto& dep_name : dependencies)
        {
            LM_LOG_DEBUG() << "Node" << node_identifier << "has dep to" << dep_name;

            graph.addDependency(node_identifier, IdentifierHash{dep_name});
        }
    }

    LM_LOG_DEBUG() << "Created dependency graph with" << graph.size() << "total nodes";
}

}  // anonymous namespace

const IdentifierHash Graph::fallback_run_target_id{Graph::recovery_state_name};

Graph::Graph(
    uint32_t max_num_nodes,
    configuration::GraphConfig& configuration,
    std::shared_ptr<WorkerQueue> job_queue,
    ProcessHandling process_handling)
    : nodes_(max_num_nodes),
      transition_builder_(nodes_),
      state_(GraphState::kSuccess),
      configuration_(configuration),
      job_queue_(job_queue),
      process_handling_(std::move(process_handling)),
      active_run_target_callback_(std::nullopt)
{
    CreateDependencyGraph(nodes_, configuration_, process_handling_, off_state_transition_timeout_);
}

Graph::~Graph()
{
    LM_LOG_DEBUG() << "Graph destroyed";
}

bool Graph::isValidRunTarget(IdentifierHash pg_state)
{
    auto it = nodes_.find(pg_state);
    return it != nodes_.end() && std::holds_alternative<RunTarget>((*it).second);
}

IComponent::RequestResult Graph::runTargetRecovery()
{
    const GraphState state = getState();
    if (!dispatchesJobs(state) && state != GraphState::kSuccess)
    {
        // Already aborting or aborted: the escalation to the fallback Run Target is under way.
        return IComponent::RequestResult::kFailure;
    }

    const IdentifierHash requested = getRequestedRunTarget();
    RecoveryAction action{};
    {
        auto it = nodes_.find(requested);
        if (it != nodes_.end() && std::holds_alternative<RunTarget>((*it).second))
        {
            action = std::get<RunTarget>((*it).second).getRecoveryAction();
        }
    }

    // The recovery is a single step: a failing recovery transition or fallback activation escalates to the fallback.
    bool recovery_transition_failed = false;
    {
        std::lock_guard<std::mutex> lock(requested_state_mutex_);
        recovery_transition_failed =
            (state == GraphState::kInTransition) && (transition_source_ == RunTargetActivationSource::kRecoveryAction);
    }

    const auto* const global_action = std::get_if<std::shared_ptr<const IGlobalRecoveryAction>>(&action);
    if (recovery_transition_failed || requested == fallback_run_target_id || global_action == nullptr ||
        *global_action == nullptr)
    {
        LM_LOG_WARN() << "No Run Target recovery action applicable for" << requested << ", escalating to"
                      << recovery_state_name;
        cancel();
        return IComponent::RequestResult::kFailure;
    }

    // req-id: comp_req__launch_man__ra_log
    LM_LOG_WARN() << "Executing Run Target recovery action of" << requested;
    const IComponent::RequestResult result = (*global_action)->recover(stop_source_.get_token(), *this);
    if (result != IComponent::RequestResult::kSuccess)
    {
        // req-id: comp_req__launch_man__ra_rt_failed_esc
        LM_LOG_ERROR() << "Run Target recovery action of" << requested << "failed, escalating to"
                       << recovery_state_name;
        cancel();
    }
    return result;
}

bool Graph::switchTo(IdentifierHash target)
{
    if (!isValidRunTarget(target))
    {
        LM_LOG_ERROR() << "Cannot switch to invalid Run Target" << target;
        return false;
    }
    setPendingState(target, RunTargetActivationSource::kRecoveryAction);
    setRequestStartTime();
    cancel();
    return true;
}

bool Graph::setState(const GraphState new_state)
{
    GraphState old_state = getState();
    const GraphState target_state = state_results[static_cast<uint8_t>(new_state)][static_cast<uint8_t>(old_state)];

    state_ = target_state;

    // kInTransition and kComponentRecovery are never entered directly from each other, so one stop source
    // is enough for both.
    // Entering a dispatching state: the jobs about to be dispatched get a fresh stop source.
    const bool starts_dispatching_jobs = !dispatchesJobs(old_state) && dispatchesJobs(target_state);
    // Leaving a dispatching state, e.g. towards kAborting or kSuccess: stop the jobs still in flight.
    const bool stops_dispatching_jobs = dispatchesJobs(old_state) && target_state != old_state;

    if (starts_dispatching_jobs)
    {
        stop_source_ = score::cpp::stop_source{};
    }
    else if (stops_dispatching_jobs)
    {
        static_cast<void>(stop_source_.request_stop());
    }

    const bool transition_successful = target_state == GraphState::kSuccess && old_state == GraphState::kInTransition;
    const bool recovery_successful =
        target_state == GraphState::kSuccess && old_state == GraphState::kComponentRecovery;

    if (transition_successful)
    {
        auto request_end_time = std::chrono::steady_clock::now();
        auto timeDiff = std::chrono::duration_cast<std::chrono::milliseconds>(request_end_time - getRequestStartTime());
        LM_LOG_INFO() << "Completed the request for Run Target" << getRequestedRunTarget() << "in" << timeDiff.count()
                      << "ms";
    }
    else if (recovery_successful)
    {
        LM_LOG_INFO() << "Component recovery complete, Run Target" << getRequestedRunTarget() << "is active";
    }
    return target_state == new_state;
}

void Graph::updateRunTargetInPlace(RunTarget& run_target, ComponentTaskType task_type)
{
    // RunTargets are updated in place, no need to queue them on the thread pool.
    if (task_type == ComponentTaskType::kActivate)
    {
        const IComponent::RequestResult result = run_target.activate(stop_source_.get_token());
        SCORE_LANGUAGE_FUTURECPP_ASSERT(result == IComponent::RequestResult::kSuccess);
    }
    else
    {
        const IComponent::RequestResult result = run_target.deactivate(stop_source_.get_token());
        SCORE_LANGUAGE_FUTURECPP_ASSERT(result == IComponent::RequestResult::kSuccess);
    }
    current_transition_->onNodeFinished(run_target.getIdentifier());
}

void Graph::queueReadyNodes()
{
    // Range-for consumes the frontier via the transition's iterator (nextReady()); RunTarget
    // completions reported inside the loop append successors that this same iteration picks up.
    for (const auto [node, action] : *current_transition_)
    {
        const ComponentTaskType task_type =
            action == Action::Start ? ComponentTaskType::kActivate : ComponentTaskType::kDeactivate;
        LM_LOG_DEBUG() << "Node" << node << "is ready for"
                       << (task_type == ComponentTaskType::kActivate ? std::string_view("activation")
                                                                     : std::string_view("deactivation"));
        Graph::Node& graph_node = nodes_[node];
        if (RunTarget* const run_target = std::get_if<RunTarget>(&graph_node))
        {
            updateRunTargetInPlace(*run_target, task_type);
        }
        else
        {
            // Queue processes for execution on worker thread; completion arrives later
            // via a ComponentEvent, draining into nodeExecuted() -> onNodeFinished().
            tryQueueNode(ComponentTask{task_type, componentOf(graph_node), stop_source_.get_token()});
        }
    }
}

void Graph::finalizeTransitionSuccess()
{
    // Also checked here; the main loop only samples every kMainLoopCycleTimeMs.
    if (cancelTransitionIfTimedOut(std::chrono::steady_clock::now()))
    {
        return;
    }

    if (active_run_target_callback_.has_value())
    {
        const IdentifierHash state = getRequestedRunTarget();

        RunTargetActivationSource source;
        if (is_initial_state_transition_)
        {
            source = RunTargetActivationSource::kInitialActivation;
        }
        else
        {
            source = transition_source_;
        }

        active_run_target_callback_.value()(state, source);
    }

    if (is_initial_state_transition_)
    {
        is_initial_state_transition_ = false;

        LM_LOG_DEBUG() << "successful initial transition at" << TIMESTAMP_MS();
    }

    setState(GraphState::kSuccess);
    tracePoint("lm:graph_transition_complete");
}

void Graph::tryQueueNode(ComponentTask task)
{
    while (dispatchesJobs(getState()))
    {
        auto push_res = job_queue_->push(task, kMaxQueueDelay);
        if (push_res)
        {
            jobs_in_progress_++;
            break;
        }
        else if (push_res.error() == ConcurrencyErrc::kTimeout)
        {
            continue;
        }
        else
        {
            // This means the job will never be queued so we'll never get the nodeExecuted() call, we need to call it
            // here
            LM_LOG_ERROR() << "Failed to queue node for execution" << push_res.error();

            // cancel() does not lock any mutex nor call this function, so there is no recursion or deadlock.
            cancel();
            break;
        }
    }
}

void Graph::startComponentRecovery(IComponent& component, std::shared_ptr<const ILocalRecoveryAction> recovery_action)
{
    LM_LOG_WARN() << "Component" << component.getIdentifier()
                  << "terminated unexpectedly, starting its recovery action";
    setState(GraphState::kComponentRecovery);
    tryQueueNode(
        ComponentTask{ComponentTaskType::kRecover, component, stop_source_.get_token(), std::move(recovery_action)});
}

bool Graph::startTransition(IdentifierHash pg_state, RunTargetActivationSource source)
{
    tracePoint("lm:graph_transition_started");
    LM_LOG_DEBUG() << "Graph starting transition to" << pg_state;
    IdentifierHash old_state_name;
    {
        std::lock_guard<std::mutex> lock(requested_state_mutex_);
        // Set before the transition can finish synchronously below, which reports the activation source.
        transition_source_ = source;
        old_state_name = requested_state_;
        requested_state_ = pg_state;
    }

    if (!isValidRunTarget(pg_state))
    {
        // Last-resort guard — callers should already reject via isValidRunTarget() (#541).
        LM_LOG_ERROR() << "Invalid Run Target" << pg_state;
        return false;
    }

    // Not request_start_time_, which also covers cancelling a transition that was still in flight.
    transition_start_time_ = std::chrono::steady_clock::now();

    bool reached_transition = setState(GraphState::kInTransition);
    static_cast<void>(reached_transition);
    // startTransition() should not be called while the graph is not in a final state
    SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE(reached_transition, "Setting state to kInTransition failed");

    current_transition_ = &transition_builder_.createTransition(pg_state, [this](IdentifierHash node) {
        return componentOf(nodes_[node]).active();
    });
    queueReadyNodes();
    if (current_transition_->isFinished())
    {
        finalizeTransitionSuccess();
    }
    return true;
}

void Graph::startInitialTransition(IdentifierHash pg_state)
{
    is_initial_state_transition_ = true;
    setRequestStartTime();
    if (!startTransition(pg_state))
    {
        is_initial_state_transition_ = false;
    }
}

bool Graph::startTransitionToOffState()
{
    // The Off state always has a RunTarget node (guaranteed by the configuration layer), so this
    // is an ordinary transition to that node: everything the Off target doesn't need is stopped,
    // and the (dependency-less) Off node is activated.
    setRequestStartTime();
    if (setState(GraphState::kInTransition))
    {
        // The Off state always has a RunTarget node, so this cannot fail.
        const bool started = startTransition(off_state_);
        SCORE_LANGUAGE_FUTURECPP_ASSERT_MESSAGE(started, "Off Run Target missing");
        return true;
    }
    return false;
}

bool Graph::isTransitioningToOff() const
{
    std::lock_guard<std::mutex> lock(requested_state_mutex_);
    return (getState() == GraphState::kInTransition) && (requested_state_ == off_state_);
}

void Graph::handleComponentEvent(const ComponentEvent& event)
{
    std::visit(
        [this](const auto& data) {
            using T = std::decay_t<decltype(data)>;
            if constexpr (std::is_same_v<T, ActivationSuccessful> || std::is_same_v<T, DeactivationComplete>)
            {
                LM_LOG_DEBUG() << "Component" << data.node_identifier << "finished"
                               << (std::is_same_v<T, ActivationSuccessful> ? std::string_view("activation")
                                                                           : std::string_view("deactivation"))
                               << "successfully";
                nodeExecuted(data.node_identifier, IComponent::RequestResult::kSuccess);
            }
            else if constexpr (std::is_same_v<T, ActivationFailed>)
            {
                LM_LOG_ERROR() << "Activation of component" << data.node_identifier << "failed";

                // If a component fails to activate during the fallback_run_target transition,
                // the last-resort recovery has itself failed — escalate immediately.
                // kInTransition guards against the forced-cancellation case: a forced request
                // moves the graph to kAborting synchronously before this event is processed,
                // so kInTransition here means the failure is genuine, not a cancelled job.
                if (getRequestedRunTarget() == fallback_run_target_id && getState() == GraphState::kInTransition)
                {
                    LM_LOG_FATAL() << "Component" << data.node_identifier << "failed to activate during "
                                   << recovery_state_name << " transition. Triggering watchdog reset.";
                    watchdog::onCriticalError(
                        watchdog::CriticalErrorType::kFallbackRunTarget,
                        "Component activation failed during fallback_run_target transition");
                }
                nodeExecuted(data.node_identifier, data.reason);
                tracePoint("lm:graph_transition_failed");
            }
            else if constexpr (std::is_same_v<T, ComponentRecoverySuccessful>)
            {
                LM_LOG_INFO() << "Component" << data.node_identifier << "recovered successfully";
                nodeExecuted(data.node_identifier, IComponent::RequestResult::kSuccess);
            }
            else if constexpr (std::is_same_v<T, ComponentRecoveryFailed>)
            {
                LM_LOG_ERROR() << "Recovery of component" << data.node_identifier << "failed";
                // req-id: comp_req__launch_man__ra_comp_failed_esc
                nodeExecuted(data.node_identifier, data.reason);
            }
            else if constexpr (std::is_same_v<T, UnexpectedTermination>)
            {
                SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE(
                    nodes_.find(data.node_identifier) != nodes_.end(),
                    "Invalid component identifier in UnexpectedTermination event");

                IComponent& failingComponent = componentOf(nodes_[data.node_identifier]);

                // When fallback_run_target is active or being activated, no further recovery is
                // possible regardless of what recovery action is configured. Invoke the
                // unrecoverable failure callback immediately, then cancel to clean up graph state.
                //
                // kAborting is excluded: a forced request moves the graph to kAborting
                // synchronously before this event is processed, so kAborting means the transition
                // was intentionally cancelled and the callback must not fire.
                // kInTransition is included: a component crash during fallback activation is
                // just as unrecoverable as one after it became active.
                const GraphState current_state = getState();
                const bool fallback_is_active = current_state == GraphState::kSuccess ||
                                                current_state == GraphState::kComponentRecovery ||
                                                current_state == GraphState::kInTransition;
                if (getRequestedRunTarget() == fallback_run_target_id && fallback_is_active)
                {
                    LM_LOG_FATAL() << "Component" << failingComponent.getIdentifier()
                                   << "terminated unexpectedly during " << recovery_state_name
                                   << ". Triggering watchdog reset.";
                    watchdog::onCriticalError(
                        watchdog::CriticalErrorType::kFallbackRunTarget,
                        "Component terminated unexpectedly while fallback_run_target was active");
                }
                else
                {
                    std::visit(
                        [this, &failingComponent](const auto action) {
                            using Action = std::decay_t<decltype(action)>;
                            if constexpr (std::is_same_v<Action, std::monostate>)
                            {
                                LM_LOG_WARN()
                                    << "Component" << failingComponent.getIdentifier()
                                    << "terminated unexpectedly with no configured recovery action, escalating";
                                // req-id: comp_req__launch_man__ra_comp_failed_esc
                                static_cast<void>(runTargetRecovery());
                            }
                            else if constexpr (std::is_same_v<Action, std::shared_ptr<const ILocalRecoveryAction>>)
                            {
                                SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG(action != nullptr);
                                const GraphState state = getState();
                                const bool in_recoverable_state =
                                    state == GraphState::kSuccess || state == GraphState::kComponentRecovery;
                                if (in_recoverable_state)
                                {
                                    startComponentRecovery(failingComponent, action);
                                }
                                else
                                {
                                    LM_LOG_WARN() << "Component" << failingComponent.getIdentifier()
                                                  << "terminated unexpectedly during" << toString(state)
                                                  << "its recovery action is not executed, escalating";
                                    // req-id: comp_req__launch_man__ra_comp_failure_switch
                                    static_cast<void>(runTargetRecovery());
                                }
                            }
                            else
                            {
                                LM_LOG_WARN() << "Component" << failingComponent.getIdentifier()
                                              << "terminated unexpectedly, escalating";
                                static_cast<void>(runTargetRecovery());
                            }
                        },
                        failingComponent.getRecoveryAction());
                }
            }
            else if constexpr (std::is_same_v<T, JobSkipped>)
            {
                nodeExecuted(data.node_identifier, IComponent::RequestResult::kSuccess);
            }
            else if constexpr (std::is_same_v<T, SupervisionFailure>)
            {
                SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE(
                    nodes_.find(data.process_identifier) != nodes_.end(),
                    "Invalid component identifier in SupervisionFailure event");

                IComponent& failingComponent = componentOf(nodes_[data.process_identifier]);
                failingComponent.handleSupervisionFailure(data.failure_timestamp);
            }
            else
            {
                SCORE_LANGUAGE_FUTURECPP_UNREACHABLE_MESSAGE(
                    "It is a programmer error to call handleComponentEvent with an unhandled type.");
            }
        },
        event);
}

void Graph::unblockComponentEvent(const ComponentEvent& event, const ExecErrc reason)
{
    std::visit(
        [reason](const auto& data) {
            using T = std::decay_t<decltype(data)>;
            if constexpr (std::is_same_v<T, GetActiveRunTarget>)
            {
                if (data.completion != nullptr)
                {
                    data.completion->complete(score::MakeUnexpected(reason));
                }
            }
            else if constexpr (std::is_same_v<T, SetRequestedRunTarget>)
            {
                if (data.completion != nullptr)
                {
                    data.completion->complete(score::MakeUnexpected(reason));
                }
            }
            else
            {
                SCORE_LANGUAGE_FUTURECPP_UNREACHABLE_MESSAGE(
                    "It is a programmer error to call unblockComponentEvent with anything other than "
                    "GetActiveRunTarget|SetRequestedRunTarget.");
            }
        },
        event);
}

void Graph::nodeExecuted(IdentifierHash node, IComponent::RequestResult result)
{
    bool was_last_in_queue = --jobs_in_progress_ == 0;

    if (result != IComponent::RequestResult::kSuccess)
    {
        // Failures reported by jobs of an already cancelled transition or recovery must not trigger a new recovery.
        if (dispatchesJobs(getState()))
        {
            static_cast<void>(runTargetRecovery());
        }
        else
        {
            cancel();
        }
        return;
    }

    GraphState current_state = getState();

    if (current_state == GraphState::kInTransition)
    {
        current_transition_->onNodeFinished(node);
        // Checked before queueing successors, so no further components start after the deadline.
        if (cancelTransitionIfTimedOut(std::chrono::steady_clock::now()))
        {
            return;
        }
        queueReadyNodes();
        if (current_transition_->isFinished())
        {
            finalizeTransitionSuccess();
        }
    }
    else if (current_state == GraphState::kComponentRecovery)
    {
        // The active Run Target did not change, so the activation callback is not called.
        if (was_last_in_queue)
        {
            setState(GraphState::kSuccess);
        }
    }
    else if (was_last_in_queue)
    {
        // Last outstanding job of a cancelled transition or recovery
        setState(GraphState::kUndefinedState);
    }
}

void Graph::cancel()
{
    if (is_initial_state_transition_)
    {
        is_initial_state_transition_ = false;
        LM_LOG_DEBUG() << "Failed initial transition at" << TIMESTAMP_MS();
    }

    setState(GraphState::kAborting);

    // Jobs still in flight finish the abort through nodeExecuted() once the last one reports back.
    if (jobs_in_progress_ == 0)
    {
        setState(GraphState::kUndefinedState);
    }
    tracePoint("lm:graph_transition_cancelled");
}

void Graph::forceKillProcesses()
{
    for (const auto [id, node] : nodes_)
    {
        if (const auto* const process_component = std::get_if<std::unique_ptr<Component>>(&node))
        {
            (*process_component)->forceStop();
        }
    }
}

GraphState Graph::getState() const
{
    return state_;
}

IdentifierHash Graph::getRequestedRunTarget()
{
    std::lock_guard<std::mutex> lock(requested_state_mutex_);
    return requested_state_;
}

IdentifierHash Graph::setPendingState(IdentifierHash new_state, RunTargetActivationSource source)
{
    IdentifierHash old_state = pending_.run_target;

    pending_ = PendingTransition{new_state, source};

    return old_state;
}

PendingTransition Graph::getPendingTransition() const
{
    return pending_;
}

std::string_view Graph::toString(GraphState state)
{
    switch (state)
    {
        case GraphState::kAborting:
            return "kAborting";

        case GraphState::kInTransition:
            return "kInTransition";

        case GraphState::kSuccess:
            return "kSuccess";

        case GraphState::kUndefinedState:
            return "kUndefinedState";

        case GraphState::kComponentRecovery:
            return "kComponentRecovery";

        default:
            return "Unknown Graph State";
    }
}

void Graph::setRequestStartTime()
{
    request_start_time_ = std::chrono::steady_clock::now();
}

std::chrono::time_point<std::chrono::steady_clock> Graph::getRequestStartTime()
{
    return request_start_time_;
}

std::chrono::milliseconds Graph::getRequestedRunTargetTransitionTimeout()
{
    auto it = nodes_.find(getRequestedRunTarget());
    if ((it == nodes_.end()) || !std::holds_alternative<RunTarget>((*it).second))
    {
        return std::chrono::milliseconds::zero();
    }
    return std::get<RunTarget>((*it).second).getTransitionTimeout();
}

// req-id: comp_req__launch_man__rt_activate_tout
bool Graph::cancelTransitionIfTimedOut(const std::chrono::time_point<std::chrono::steady_clock> now)
{
    if (getState() != GraphState::kInTransition)
    {
        return false;
    }

    const std::chrono::milliseconds timeout = getRequestedRunTargetTransitionTimeout();
    if (timeout == std::chrono::milliseconds::zero())
    {
        // No transition timeout configured, so the activation is not time limited.
        return false;
    }

    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - transition_start_time_);
    if (elapsed < timeout)
    {
        return false;
    }

    LM_LOG_WARN() << "Activation of Run Target" << getRequestedRunTarget()
                  << "exceeded its configured transition timeout; failing the transition";

    // A timeout of the fallback_run_target activation is unrecoverable, so escalate immediately.
    // This only runs while the graph is in kInTransition (checked above), which already excludes a
    // forced cancellation: a forced state manager request cancels the transition via cancel(), moving
    // the graph to kAborting, so we would have returned early rather than reach this point.
    if (getRequestedRunTarget() == fallback_run_target_id)
    {
        LM_LOG_FATAL() << "Transition to " << recovery_state_name << " timed out. Triggering watchdog reset.";
        watchdog::onCriticalError(
            watchdog::CriticalErrorType::kFallbackRunTarget, "Transition to fallback_run_target timed out");
    }
    // req-id: comp_req__launch_man__rt_activate_tout
    static_cast<void>(runTargetRecovery());
    return true;
}

std::chrono::milliseconds Graph::getOffStateTransitionTimeout() const
{
    return off_state_transition_timeout_;
}

void Graph::registerActiveRunTargetCallback(ActivationCallbackT callback) noexcept
{
    active_run_target_callback_ = callback;
}

}  // namespace score::mw::lifecycle::internal
