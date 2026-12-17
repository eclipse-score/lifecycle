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

#ifndef PROCESSGROUPMANAGER_HPP_INCLUDED
#define PROCESSGROUPMANAGER_HPP_INCLUDED

#include <cstddef>
#include <memory>
#include <optional>
#include <string_view>

#include "score/mw/launch_manager/alive_monitor/IAliveMonitor.hpp"
#include "score/mw/launch_manager/common/concurrency/mpmc_concurrent_queue.hpp"
#include "score/mw/launch_manager/common/concurrency/mpsc_bounded_queue.hpp"
#include "score/mw/launch_manager/common/concurrency/thread_pool.hpp"
#include "score/mw/launch_manager/common/constants.hpp"
#include "score/mw/launch_manager/common/identifier_hash.hpp"
#include "score/mw/launch_manager/configuration/config.hpp"
#include "score/mw/launch_manager/osal/wait_for_file.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_event.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_event_queue.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_task.hpp"
#include "score/mw/launch_manager/process_group_manager/details/graph.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/iprocess.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/os_handler.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/process_launcher.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/process_monitor.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/safe_process_map.hpp"
#include "score/mw/launch_manager/process_group_manager/irun_target_control.hpp"
#include "score/mw/launch_manager/recovery_client/irecovery_client.h"
#include "score/mw/launch_manager/watchdog/iwatchdog.hpp"
#include "score/mw/lifecycle/execution_error.h"
#include "score/result/result.h"

namespace score::mw::lifecycle::internal
{

/// @brief ProcessGroupManager provides the core functionality of LCM.
/// Software that is deployed to the machine, should be managed through Process Groups.
/// A Process Group (PG) can be described as a set of applications, or executable files, that should be controlled in a
/// coherent way. Through a Process Group, Launch Manager will control the life cycle of Operating System (OS)
/// processes. They will be started and stopped when State Management (SM) request so and they will be started and
/// stopped in a way, that is described by integrator through configuration. When SM request PG change,
/// ProcessGroupManager will use ConfigurationManager to figure out what processes shall be started, or stopped, as well
/// as their startup configuration. Then ProcessGroupManager will use Operating System Abstraction Layer (OSAL) to
/// start, or stop, processes as per configuration. Some of the responsibilities of ProcessGroupManager include:
///     Interaction with ConfigurationManager to ensure that, the list of processes that are running on Machine, is as
///     configured by integrator. Interaction with OSAL to start and stop processes. Interaction with OSAL to discover
///     when processes terminated in an unexpected way. Fulfilling PG State transitions requests from SM, as well as
///     informing SM about unexpected problems (for example process crashes).
class ProcessGroupManager final : public IRunTargetControl
{
    /// @brief Queue through which component tasks are passed to the worker threads.
    using WorkerQueue =
        MPMCConcurrentQueue<std::optional<ComponentTask>, static_cast<std::size_t>(ProcessLimits::kMaxProcesses)>;

    /// @brief Queue of Run Target requests waiting for the ongoing transition to finish.
    using PendingActivationQueue = MpscBoundedQueue<IdentifierHash>;

  public:
    /// @brief Constructs a manager with the configuration and services needed to manage components.
    /// @param config Component definitions, dependencies and Run Target configuration.
    /// @param alive_monitor Service responsible for monitoring component health.
    /// @param recovery_client Client delivering recovery requests on supervision failures.
    /// @param watchdog The watchdog initialized at the end of initialize() and serviced during the main loop. Must not
    /// be nullptr.
    /// @param process_interface The interface used to launch and terminate processes. Defaults to the POSIX
    /// ProcessLauncher.
    ProcessGroupManager(
        configuration::GraphConfig&& config,
        std::unique_ptr<saf::daemon::IAliveMonitor> alive_monitor,
        std::shared_ptr<IRecoveryClient> recovery_client,
        std::unique_ptr<score::mw::lifecycle::watchdog::IWatchdog> watchdog,
        std::unique_ptr<osal::IProcess> process_interface = std::make_unique<osal::ProcessLauncher>());

    /// @brief Initializes the process group manager.
    /// Creates the process map, worker threads and worker job queues.
    /// @return Returns true if initialization was successful, false otherwise.
    bool initialize();

    /// @brief De-initialises the process group manager
    /// deletes worker threads, worker jobs and the process map and then de-initialises the configuration manager
    void deinitialize();

    /// @brief Self-initiates the state transition to Startup, then enters
    /// and remains in a loop polling state managers and process groups using the
    /// `processGroupHandler()` methods until a shutdown is requested, then transitions all the
    /// process groups to the "Off" state before returning. Each time a piece of work is serviced, wait on
    /// the semaphore so as not to consume cpu cycles unduly.
    /// @return Returns true if the process group manager ran successfully, false otherwise.
    bool run();

    /// @brief Requests the shutdown, as though SIGTERM had been sent. Can be called from any thread.
    void cancel();

    [[nodiscard]] score::Result<IdentifierHash> getActiveRunTarget() const noexcept override;

    [[nodiscard]] score::Result<void> setRequestedRunTarget(IdentifierHash run_target, bool force) noexcept override;

    void registerActiveRunTargetCallback(ActivationCallbackT callback) noexcept override;

    /// @brief Same as cancel(): run() leaves its main loop and transitions all process groups to "Off".
    /// @return kShuttingDown if a fast shutdown was already requested.
    [[nodiscard]] score::Result<void> requestShutdown() noexcept override;

    /// @brief Posts FastShutdownRequested, so run() leaves its main loop and returns without stopping any process.
    /// @return kShuttingDown if a shutdown, regular or fast, was already requested.
    [[nodiscard]] score::Result<void> requestFastShutdown() noexcept override;

  private:
    /// @brief Drains every ComponentEvent currently queued to the (single) graph managed by this
    /// ProcessGroupManager.
    void processComponentEvents();

    /// @brief Manage the process group by starting any pending transitions that were requested
    /// @details If the Graph is in the correct state to start a transition (i.e. `kSuccess` or `kUndefined`)
    /// and the pending state is valid and not equal to the last requested state, attempt to start
    /// the transition. If starting the transition fails, it must be because the requested state
    /// is invalid, so set the pending response to `kSetStateInvalidArguments`.
    /// @param pg Reference of the process group to manage.
    void processGroupHandler(Graph& pg);

    /// @brief Start the initial transition to the machine process group startup state.
    /// @details Starts the transition of the graph to the initial Run Target of the configuration by calling the
    /// graph's `startInitialTransition()` method.
    /// @return Always true.
    bool startInitialTransition();

    /// @brief Process a state transition request
    void processStateTransition();

    /// @brief process a get execution error request
    /// @details If the process group given in the `process_group_state_` exists:\n
    ///     if the corresponding graph is in the `kUndefined` state:\n
    ///         set the `execution_error_code_` of the message to the result of calling `getLastExecutionError` method
    ///         of the graph\n set the request code of the message to `kExecutionErrorRequestSuccess`\n
    ///     else:\n
    ///         set the request code of the message to `kExecutionErrorRequestFailed`\n
    /// else:\n
    ///     set the request code of the message to `kExecutionErrorInvalidArguments`
    void processGetExecutionError();

    /// @brief process a request to get the initial machine state transition result
    /// @details if `graph_` is a null pointer:\n
    ///     set the request code of the message to `kInitialMachineStateNotSet`\n
    /// else:\n
    ///     wait for `initial_state_transition_result_` to be not equal to `kInitialMachineStateNotSet`\n
    ///     set the request code of the message to be equal to `initial_state_transition_result_`
    void processGetInitialMachineStateTransitionResult();

    /// @brief Send all process groups to the "Off" state
    /// @details Cancels a transition which is not already heading to the "Off" state, starts the transition to "Off"
    /// and waits for it to complete. Both waits together are bounded by the Off transition timeout plus the SIGKILL
    /// grace, after which the remaining processes are killed forcefully.
    /// @warning Side effect: Depending if it is needed to forcefully terminate processes, worker jobs might be stopped
    /// after this call
    void allProcessGroupsOff();

    /// @brief Ends the Launch Manager without stopping any process, for the fast shutdown.
    /// @details Drops the queued activations and cancels the ongoing transition or recovery, but skips the transition
    /// to "Off": every started process keeps running, also one whose activation is cancelled.
    void leaveAllProcessesRunning();

    /// @brief Cancels the ongoing transition or recovery and waits until the cancellation is finished.
    void cancelOngoingTransition();

    /// @brief Handles the events that arrive while waiting for a transition during the shutdown.
    void drainShutdownEvents();

    /// @brief Stops the event queue and rejects the requests still queued with kShuttingDown.
    void stopAcceptingRequests();

    /// @brief Initializes the process groups.
    /// @return Returns true if initialization was successful, false otherwise.
    bool initializeProcessGroups();

    /// @brief Creates process component objects, including the job queue and worker threads.
    void createProcessComponentsObjects(std::size_t total_processes);

    /// @brief Respond to a GetActiveRunTarget event.
    void handleGetActiveRunTarget(GetActiveRunTarget* event) const noexcept;

    /// @brief Respond to a SetRequestedRunTarget event.
    void handleSetRequestedRunTarget(SetRequestedRunTarget* event) noexcept;

    /// @brief Unblock a GetActiveRunTarget or SetRequestedRunTarget request with the given reason.
    /// @return true if the event was a request and was unblocked, false otherwise.
    bool unblockRequests(const ComponentEvent& event, ExecErrc reason) noexcept;

    /// @brief Discard all queued run target requests, logging each one that is dropped.
    /// @param reason Why the queue is being cleared, for the log.
    void clearQueuedActivations(std::string_view reason) noexcept;

    /// @brief Whether a new request has to wait for the current activation to finish.
    [[nodiscard]] bool isActivationBusy() const noexcept;

    /// @brief Component and Run Target configuration used to construct the graph.
    configuration::GraphConfig configuration_;

    /// @brief OS abstraction used by component actions to launch and control processes.
    std::unique_ptr<osal::IProcess> process_interface_;

    /// @brief Waits for FileState ready conditions; injected into Component via ProcessHandling.
    osal::FileWaiter file_waiter_;

    /// @brief Matches process IDs with components and handles early process termination.
    std::shared_ptr<SafeProcessMap> process_map_;

    /// @brief Worker pool executing component activation and deactivation tasks.
    std::unique_ptr<ThreadPool<ComponentTask>> thread_pool_;

    /// @brief Queue of component tasks consumed by the worker pool.
    std::shared_ptr<WorkerQueue> worker_jobs_;

    /// @brief Dependency graph managing component and Run Target transitions.
    std::shared_ptr<Graph> graph_{nullptr};

    /// @brief Monitors component health and supplies the factory for alive supervision.
    std::unique_ptr<saf::daemon::IAliveMonitor> alive_monitor_;

    /// @brief Executes component tasks and publishes their results and unexpected terminations.
    std::unique_ptr<ProcessMonitor> process_monitor_;

    /// @brief Waits for child process termination and forwards exit statuses to the process map.
    std::unique_ptr<OsHandler> os_handler_;

    /// @brief Queue of ComponentEvents produced by worker/OS-handler threads and drained by run()
    /// on the main thread, so all Graph state mutations happen from a single thread.
    std::unique_ptr<ComponentEventQueue> event_queue_{};

    /// @brief Run Target requests waiting for the ongoing transition to finish.
    /// @details Only accessed from the main loop thread (event handling and processGroupHandler()).
    PendingActivationQueue pending_activation_queue_{kPendingActivationQueueCapacity};

    /// @brief Receives recovery requests; supervision failures are forwarded to the event queue by a callback.
    std::shared_ptr<score::mw::lifecycle::IRecoveryClient> recovery_client_{};

    /// @brief The watchdog serviced during the main loop.
    std::unique_ptr<score::mw::lifecycle::watchdog::IWatchdog> watchdog_;

    /// @brief Set when the main loop processes ShutdownRequested or FastShutdownRequested. Only accessed from the
    /// main loop thread.
    bool shutdown_requested_{false};

    /// @brief Set when the main loop processes FastShutdownRequested. Only accessed from the main loop thread.
    bool fast_shutdown_requested_{false};
};

}  // namespace score::mw::lifecycle::internal

#endif  /// PROCESSGROUPMANAGER_HPP_INCLUDED
