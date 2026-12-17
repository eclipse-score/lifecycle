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
#ifndef OS_HANDLER_HPP_INCLUDED
#define OS_HANDLER_HPP_INCLUDED

#include <sys/types.h>
#include <signal.h>
#include <chrono>
#include <cstdint>
#include <memory>

#include "score/mw/launch_manager/process_group_manager/details/process/safe_process_map.hpp"
#include "score/os/sys_wait.h"
#include "score/os/utils/signal.h"
#include "score/os/utils/signal_impl.h"
#include <score/jthread.hpp>
#include <score/stop_token.hpp>

namespace score::mw::lifecycle::internal
{

/// @brief Delay between two collections of terminated child processes, used only if waiting for SIGCHLD fails.
constexpr std::chrono::milliseconds OS_HANDLER_LOOP_DELAY{100};

/// @brief The OsHandler class notifies a Component when a child process terminates.
/// The Component object is responsible for handling process termination.
/// The OsHandler runs as a separate thread, usually initiated by the process group manager.
/// There will only be one instance of OsHandler during the Launch Manager's lifetime.
/// @details The thread waits for SIGCHLD and then collects every terminated child process with a non-blocking
/// waitpid(). It never blocks in wait(), so it can be stopped while child processes are still running, as after a
/// fast shutdown.
/// SIGCHLD must be blocked in every thread of the process, so that only this thread receives it. The OsHandler makes
/// sure that SIGCHLD is not ignored (SIG_IGN), because terminated child processes would then be reaped automatically.
/// If it cannot set the action for SIGCHLD, it reports a critical error.
class OsHandler final
{
  public:
    /// @brief Constructs an OsHandler with safe process map, SysWait and Signal interfaces.
    /// This constructor initializes the OsHandler, starts its execution thread, and prepares it to handle process
    /// terminations.
    /// @param map A reference to a SafeProcessMap that stores the mapping of processes to be managed.
    /// @param sys_wait A reference to a score::os::SysWait instance used to collect terminated child processes.
    ///        Defaults to the production singleton. A mock can be injected for testing.
    /// @param signal OS abstraction used to wait for SIGCHLD. A mock can be injected for testing.
    OsHandler(
        SafeProcessMap& map,
        score::os::SysWait& sys_wait = score::os::SysWait::instance(),
        std::unique_ptr<score::os::Signal> signal = std::make_unique<score::os::SignalImpl>());

    /// @brief Stops the thread and joins it. Returns also while child processes are still running.
    ~OsHandler();

    // Rule of five
    /// @brief No copy constructor needed.
    OsHandler(const OsHandler&) = delete;
    /// @brief No copy assignment operator needed.
    OsHandler& operator=(const OsHandler&) = delete;
    /// @brief No move constructor needed.
    OsHandler(OsHandler&&) = delete;
    /// @brief No move assignment operator needed.
    OsHandler& operator=(OsHandler&&) = delete;

  private:
    /// @brief Main run function for the os handler's thread.
    /// Collects the terminated child processes each time SIGCHLD is received, until a stop is requested.
    /// If waiting for SIGCHLD fails, it collects them periodically instead.
    void run(const score::cpp::stop_token& stop_token);

    /// @brief Collects every terminated child process with a non-blocking waitpid(). One SIGCHLD can stand for
    /// several terminated child processes, because pending signals are not queued.
    void collectTerminatedChildren();

    /// @brief Passes the exit status of a terminated child process to the findTerminated method of SafeProcessMap,
    /// which matches it with the corresponding Component and notifies the termination handler.
    void reportTermination(pid_t pid, std::int32_t wait_status);

    /// @brief A reference to a SafeProcessMap that stores the mapping of processes to be managed.
    SafeProcessMap& safe_process_map_;
    /// @brief Interface to collect terminated child processes.
    score::os::SysWait& sys_wait_;
    /// @brief Interface to wait for SIGCHLD.
    std::unique_ptr<score::os::Signal> signal_;
    /// @brief The SIGCHLD action before the OsHandler set its own, restored on destruction.
    struct sigaction previous_child_action_{};
    /// @brief Thread object to manage execution of the run method. Declared last, so that it starts after and is
    /// joined before the members it uses.
    score::cpp::jthread os_handler_;
};

}  // namespace score::mw::lifecycle::internal

#endif  /// OS_HANDLER_HPP_INCLUDED
