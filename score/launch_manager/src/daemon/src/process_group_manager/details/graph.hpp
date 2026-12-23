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

#ifndef GRAPH_HPP_INCLUDED
#define GRAPH_HPP_INCLUDED

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "score/mw/launch_manager/common/concurrency/mpmc_concurrent_queue.hpp"
#include "score/mw/launch_manager/common/identifier_hash.hpp"
#include "score/mw/launch_manager/configuration/config.hpp"
#include "score/mw/launch_manager/osal/semaphore.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_event.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_of.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_task.hpp"
#include "score/mw/launch_manager/process_group_manager/details/dependency_graph.hpp"
#include "score/mw/launch_manager/process_group_manager/details/igraph.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/iprocess.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/process_handling.hpp"
#include "score/mw/launch_manager/process_group_manager/details/transition.hpp"
#include "score/mw/launch_manager/process_group_manager/irun_target_control.hpp"
#include "score/mw/launch_manager/process_group_manager/run_target.hpp"
#include "score/mw/lifecycle/details/lm_control_service.h"
#include "score/mw/lifecycle/run_target_activation_source.hpp"
#include <score/stop_token.hpp>

namespace score::mw::lifecycle::internal
{

/// @brief Queue through which component tasks are passed to the worker threads.
using WorkerQueue =
    MPMCConcurrentQueue<std::optional<ComponentTask>, static_cast<std::size_t>(ProcessLimits::kMaxProcesses)>;

/// @brief GraphState - the graph/process group state.
/// @details Enumeration representing the state of the graph.
/// @note The allowed/disallowed states are managed by
/// the private method setState, which ensures valid transitions
/// between states. Invalid transitions are replaced by a valid new state.
/// The state transition logic is implemented in the setState method.
/// @verbatim
///    Old state       .  Requested State     .  New state
/// -------------------+----------------------+--------------------
/// kSuccess           | kInTransition        | kInTransition
/// kSuccess           | kAborting            | kUndefinedState
/// kSuccess           | kUndefinedState      | kUndefinedState
/// kSuccess           | kComponentRecovery   | kComponentRecovery
/// -------------------+----------------------+--------------------
/// kInTransition      | kSuccess             | kSuccess
/// kInTransition      | kAborting            | kAborting
/// kInTransition      | kUndefinedState      | kAborting
/// kInTransition      | kComponentRecovery   | kInTransition
/// -------------------+----------------------+--------------------
/// kAborting          | kSuccess             | kUndefinedState
/// kAborting          | kInTransition        | kAborting
/// kAborting          | kUndefinedState      | kUndefinedState
/// kAborting          | kComponentRecovery   | kAborting
/// -------------------+----------------------+--------------------
/// kUndefinedState    | kSuccess             | kUndefinedState
/// kUndefinedState    | kInTransition        | kInTransition
/// kUndefinedState    | kAborting            | kUndefinedState
/// kUndefinedState    | kComponentRecovery   | kUndefinedState
/// -------------------+----------------------+--------------------
/// kComponentRecovery | kSuccess             | kSuccess
/// kComponentRecovery | kInTransition        | kAborting
/// kComponentRecovery | kAborting            | kAborting
/// kComponentRecovery | kUndefinedState      | kAborting
/// @endverbatim
enum class GraphState : std::uint_least8_t
{
    ///@brief Graph is not running and process group state is known
    kSuccess = 0U,

    ///@brief Graph is running, process group state is in transition
    kInTransition = 1U,

    ///@brief Graph is running but the transition has been aborted (error or cancellation because a new
    /// transition is pending); process group state is not known
    kAborting = 2U,

    ///@brief Graph is not running but process group state is not known
    kUndefinedState = 3U,

    ///@brief At least one component-local recovery action is being executed. The requested Run Target is still
    /// considered active.
    kComponentRecovery = 4U
};

/// @details Allowed transitions:
/// -------------------
/// kSuccess           -> kInTransition
/// kSuccess           -> kUndefinedState
/// kSuccess           -> kComponentRecovery
/// kInTransition      -> kSuccess
/// kInTransition      -> kAborting
/// kAborting          -> kUndefinedState
/// kUndefinedState    -> kInTransition
/// kComponentRecovery -> kSuccess
/// kComponentRecovery -> kAborting
///
/// Disallowed transitions:                   Replaced by
/// --------------------------------------------------------
/// kSuccess           -> kAborting          kUndefinedState
/// kInTransition      -> kUndefinedState    kAborting
/// kInTransition      -> kComponentRecovery kInTransition
/// kAborting          -> kSuccess           kUndefinedState
/// kAborting          -> kInTransition      kAborting
/// kAborting          -> kComponentRecovery kAborting
/// kUndefinedState    -> kSuccess           kUndefinedState
/// kUndefinedState    -> kAborting          kUndefinedState
/// kUndefinedState    -> kComponentRecovery kUndefinedState
/// kComponentRecovery -> kInTransition      kAborting
/// kComponentRecovery -> kUndefinedState    kAborting
// clang-format off
static constexpr GraphState state_results[][static_cast<uint>(GraphState::kComponentRecovery) + 1U] = {
    //from kSuccess                    kInTransition               kAborting                    kUndefinedState               kComponentRecovery              to new_state
    {GraphState::kSuccess,            GraphState::kSuccess,       GraphState::kUndefinedState, GraphState::kUndefinedState, GraphState::kSuccess},            // kSuccess
    {GraphState::kInTransition,       GraphState::kInTransition,  GraphState::kAborting,       GraphState::kInTransition,   GraphState::kAborting},           // kInTransition
    {GraphState::kUndefinedState,     GraphState::kAborting,      GraphState::kAborting,       GraphState::kUndefinedState, GraphState::kAborting},           // kAborting
    {GraphState::kUndefinedState,     GraphState::kAborting,      GraphState::kUndefinedState, GraphState::kUndefinedState, GraphState::kAborting},           // kUndefinedState
    {GraphState::kComponentRecovery,  GraphState::kInTransition,  GraphState::kAborting,       GraphState::kUndefinedState, GraphState::kComponentRecovery}  // kComponentRecovery
};
// clang-format on

/// @brief A Run Target waiting to be activated, and why it was requested.
struct PendingTransition
{
    /// @brief Run Target to activate, or an empty identifier if no transition is pending.
    IdentifierHash run_target{""};
    /// @brief Reason for requesting the pending activation.
    RunTargetActivationSource source{RunTargetActivationSource::kStateManagerRequest};
};

/// @brief Manages the processes and state transitions for a single process group.
///
/// Each Graph holds a set of Component instances (one per process) arranged in a
/// dependency graph. During a state transition the Graph stops processes that are no longer
/// needed and starts the ones required for the new state, respecting dependency order. If
/// the transition completes without errors the graph enters kSuccess. Otherwise it enters
/// kUndefinedState.
class Graph final : public IGraph
{
  public:
    /// @brief A node of the graph, holding one of the currently supported component implementations.
    /// @details A Component cannot be moved, so it is held by pointer.
    using Node = std::variant<std::unique_ptr<Component>, RunTarget>;

    /// @brief Name of the Run Target used for shutdown.
    static constexpr std::string_view off_state_name{"Off"};
    /// @brief Name of the fallback Run Target used for recovery.
    static constexpr std::string_view recovery_state_name{"fallback_run_target"};
    /// @brief Pre-computed IdentifierHash of fallback_run_target, cached for direct comparison.
    static const IdentifierHash fallback_run_target_id;

    /// @brief Constructor to initialize a Graph object.
    /// @param max_num_nodes Maximum number of nodes this graph can hold.
    /// @param configuration Configuration containing Run Target and component information.
    /// @param job_queue Queue to push component jobs to for multithreaded processing.
    /// @param process_handling The interfaces used to start, stop and report on the OS processes.
    Graph(
        uint32_t max_num_nodes,
        configuration::GraphConfig& configuration,
        std::shared_ptr<WorkerQueue> job_queue,
        ProcessHandling process_handling);

    /// @brief Destructor to clean up resources used by the Graph object.
    ~Graph() override;

    /// @brief Copy constructor (deleted).
    Graph(const Graph&) = delete;

    /// @brief Copy assignment operator (deleted).
    Graph& operator=(const Graph&) = delete;

    /// @brief Move constructor(deleted).
    Graph(Graph&&) noexcept = delete;

    /// @brief Move assignment operator(deleted).
    Graph& operator=(Graph&&) noexcept = delete;

    /// @brief Applies a ComponentEvent to this graph.
    /// @param event The event to process.
    void handleComponentEvent(const ComponentEvent& event);

    /// @brief Completes the slot attached to certain events.
    /// Does not follow through on the request, the event is ignored.
    /// @param event The event to complete.
    /// @param reason The error code containing the reason for ignoring the request.
    void unblockComponentEvent(const ComponentEvent& event, const ExecErrc reason);

    /// @brief Cancel the ongoing transition or component recovery, because a new state has been requested or because
    /// of a failure. Stops ongoing jobs and sets the graph state to kAborting.
    /// If no jobs are in progress, transitions immediately to kUndefinedState; otherwise the last finishing job does
    /// so in nodeExecuted().
    void cancel() override;

    /// @brief Begin transitioning this process group to the given state.
    /// @return False if pg_state is not a recognized Run Target in this graph's configuration; the
    /// transition is not started in that case. True otherwise.
    /// @param pg_state The target process group state.
    /// @param source Why the transition is started; reported to the activation callback unless this is the
    /// initial transition (always kInitialActivation).
    bool startTransition(
        IdentifierHash pg_state,
        RunTargetActivationSource source = RunTargetActivationSource::kStateManagerRequest);

    /// @return True if pg_state is a Run Target known to this graph's configuration.
    /// @param pg_state The process group state to check.
    bool isValidRunTarget(IdentifierHash pg_state);

    /// @brief Executes the Run Target recovery action of the requested Run Target, e.g. after a component failure
    /// the component could not recover from, or a failed or timed out transition.
    /// @details Escalates to the fallback Run Target (via cancel()) if the action is absent, fails, or the failure
    /// occurred during a recovery transition or the fallback Run Target. Does nothing if the graph is already
    /// aborting.
    /// @return The result of the recovery action, kFailure if it could not be executed.
    IComponent::RequestResult runTargetRecovery();

    /// @brief Switch to @p target as a recovery action (see IGraph::switchTo()). Unlike startTransition(), this can be
    /// called in any graph state: the target is set pending and the ongoing transition or recovery is cancelled.
    /// @return False if @p target is not a Run Target of this graph; nothing is changed in that case.
    bool switchTo(IdentifierHash target) override;

    /// @brief Begin the initial machine group startup transition.
    /// Behaves like startTransition but also reports the initial state transition result
    /// to the ProcessGroupManager on failure.
    /// @param pg_state The initial machine group startup state.
    void startInitialTransition(IdentifierHash pg_state);

    /// @brief Begin transitioning this process group to the "Off" state.
    /// Stops all processes in the group even if no explicit "Off" state is configured.
    /// @return True if the transition was started. False if the graph could not enter kInTransition.
    bool startTransitionToOffState();

    /// @return True if the graph is currently transitioning to the Off state.
    bool isTransitioningToOff() const;

    /// @return The current graph state.
    GraphState getState() const;

    /// @return The currently requested Run Target.
    /// @note Only meaningful when getState() returns GraphState::kSuccess or GraphState::kComponentRecovery.
    IdentifierHash getRequestedRunTarget();

    /// @brief Replaces the pending state with new_state and returns the previous pending state.
    /// @param new_state The new pending state to set.
    /// @param source Why the pending transition was requested (see startTransition()).
    /// @return The previous pending state.
    IdentifierHash setPendingState(
        IdentifierHash new_state,
        RunTargetActivationSource source = RunTargetActivationSource::kStateManagerRequest) override;

    /// @return The pending state together with why it was requested.
    PendingTransition getPendingTransition() const;

    /// @brief A utility function that converts codes to strings for logging purposes
    /// @param state The state to convert
    /// @return A string representing the state
    static std::string_view toString(GraphState state);

    /// @brief Records the current time as the start of a state transition request.
    void setRequestStartTime() override;

    /// @return The timestamp recorded at the start of the current state transition request.
    std::chrono::time_point<std::chrono::steady_clock> getRequestStartTime();

    /// @brief Cancels the transition in progress if it has reached its Run Target's transition timeout.
    /// @details Does nothing when the graph is not in transition or no timeout is configured.
    /// @param now Point in time to check against.
    /// @return True if the transition was cancelled.
    bool cancelTransitionIfTimedOut(std::chrono::time_point<std::chrono::steady_clock> now);

    /// @brief For forced shutdown, kill all leftover processes
    void forceKillProcesses();

    /// @brief Returns the configured transition timeout for the Off state
    /// @details This is the timeout configured for the RunTarget named "Off" in the configuration, or a default value
    /// if not configured.
    /// @return The timeout in milliseconds, or zero if there is no configured timeout.
    std::chrono::milliseconds getOffStateTransitionTimeout() const;

    /// @brief Register a callback to be fired when the active Run Target changes.
    void registerActiveRunTargetCallback(ActivationCallbackT callback) noexcept;

  private:
    /// @brief Reports that a node has finished executing, enqueuing successors or updating the graph state if a
    /// transition has finished.
    void nodeExecuted(IdentifierHash node, IComponent::RequestResult result);

    /// @brief Sets the current state of the graph.
    /// @param new_state The new state to set for the graph.
    /// @returns False if the requested state was not set
    bool setState(GraphState new_state);

    /// @brief Pushes the given task onto the worker queue while the graph is in transition or component recovery.
    /// Retries on timeout.
    /// @param task The task to enqueue.
    void tryQueueNode(ComponentTask task);

    /// @brief Enters kComponentRecovery and queues the local recovery action of @p component.
    void startComponentRecovery(IComponent& component, std::shared_ptr<const ILocalRecoveryAction> recovery_action);

    /// @brief Every node that is ready to execute is either executed in place (RunTarget) or queued for execution
    /// (Component).
    void queueReadyNodes();

    /// @brief Executes a RunTarget's activation/deactivation in place
    /// @details Since a RunTarget is a virtual node with no work to do
    /// and reports its completion to the current transition immediately.
    void updateRunTargetInPlace(RunTarget& run_target, ComponentTaskType task_type);

    /// @brief Common tail of a transition that finished without error: moves the graph to
    /// kSuccess, posts kSetStateSuccess, and reports initial-state-transition success if this
    /// was the initial transition.
    void finalizeTransitionSuccess();

    /// @brief Returns the transition timeout configured for the Run Target currently being activated.
    /// @details A timeout of zero means none was configured, in which case the activation is not time
    ///          limited. Zero is also returned when the requested node is not a Run Target.
    /// @return The configured transition timeout, or zero.
    std::chrono::milliseconds getRequestedRunTargetTransitionTimeout();

    /// @brief Number of queued component jobs whose completion has not yet been processed.
    int32_t jobs_in_progress_{0};

    /// @brief Nodes for all unique processes in this process group, plus a virtual RunTarget node
    /// per configured ProcessGroupState.
    DependencyGraph<IdentifierHash, Node> nodes_;

    /// @brief Builder for creating the transition object for the current state transition.
    TransitionBuilder<IdentifierHash, Node> transition_builder_;

    /// @brief The currently active transition or nullptr before the first one starts.
    Transition<IdentifierHash, Node>* current_transition_{nullptr};

    /// @brief Current state of the graph.
    GraphState state_{GraphState::kSuccess};

    /// @brief the requested Run Target.
    IdentifierHash requested_state_{};

    /// @brief Mutex protecting concurrent access to requested_state_.
    mutable std::mutex requested_state_mutex_{};

    /// @brief Configuration used to construct graph nodes and Run Targets.
    configuration::GraphConfig& configuration_;

    /// @brief Queue to push component tasks to
    std::shared_ptr<WorkerQueue> job_queue_;

    /// @brief The interfaces passed to the process nodes to control their OS processes
    ProcessHandling process_handling_;

    /// @brief True while the initial Run Target transition is being handled.
    bool is_initial_state_transition_{false};

    /// @brief Why the current transition was started
    RunTargetActivationSource transition_source_{RunTargetActivationSource::kStateManagerRequest};

    /// @brief The pending state transition, if any
    PendingTransition pending_{};

    /// @brief Constant for Off state.
    const IdentifierHash off_state_{"Off"};

    /// @brief Monotonic timestamp recorded at the start of a transition request.
    std::chrono::time_point<std::chrono::steady_clock> request_start_time_{};
    /// @brief Stores the timestamp taken when the transition in progress started
    std::chrono::time_point<std::chrono::steady_clock> transition_start_time_{};

    /// @brief Stop token generator for transitions and component recoveries.
    score::cpp::stop_source stop_source_;

    /// @brief Transition timeout for Off state
    std::chrono::milliseconds off_state_transition_timeout_{0};

    /// @brief Optional callback reporting successful Run Target activation and its source.
    std::optional<ActivationCallbackT> active_run_target_callback_;
};

}  // namespace score::mw::lifecycle::internal

#endif  /// GRAPH_HPP_INCLUDED
