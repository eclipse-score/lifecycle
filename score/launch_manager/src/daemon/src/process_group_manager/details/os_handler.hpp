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

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

#include "score/mw/launch_manager/process_group_manager/details/safe_process_map.hpp"
#include "score/os/sys_wait.h"
#include "score/os/utils/thread.h"

namespace score::mw::lifecycle::internal
{

/// @brief Delay duration between successive iterations of the OsHandler's main loop when no processes are terminating.
/// This constant prevents the OsHandler from consuming excessive CPU resources by sleeping for a specified duration
/// if no processes are detected to be terminating.
constexpr std::chrono::milliseconds OS_HANDLER_LOOP_DELAY{50};

/// @brief The OsHandler class notifies a Component when a child process terminates.
/// The Component object is responsible for handling process termination.
/// The OsHandler runs as a separate thread, usually initiated by the process group manager.
/// There will only be one instance of OsHandler during the Launch Manager's lifetime.
class OsHandler final
{
  public:
    /// @brief Constructs an OsHandler with safe process map and SysWait interface.
    /// This constructor initializes the OsHandler, starts its execution thread, and prepares it to handle process
    /// terminations.
    /// @param map A reference to a SafeProcessMap that stores the mapping of processes to be managed.
    /// @param sys_wait A reference to a score::os::SysWait instance used to wait for child process termination.
    ///        Defaults to the production singleton. A mock can be injected for testing.
    /// @param loop_delay Duration to sleep between iterations when no process has terminated.
    ///        Defaults to OS_HANDLER_LOOP_DELAY. Tests may inject a different value.
    OsHandler(
        SafeProcessMap& map,
        score::os::SysWait& sys_wait = score::os::SysWait::instance(),
        std::chrono::milliseconds loop_delay = OS_HANDLER_LOOP_DELAY)
        : safe_process_map_(map), sys_wait_(sys_wait), loop_delay_(loop_delay)
    {
        score::os::set_thread_name(os_handler_, "os_handler");
    }

    /// @brief Stops and and destroy the execution of the OsHandler's thread by setting the is_running_ flag to false,
    /// waking the thread if it is sleeping between iterations, and then joining the thread to ensure proper
    /// termination.
    ~OsHandler()
    {
        {
            // The flag is set under the mutex so the wakeup cannot be lost between the thread's predicate check
            // and it starting to wait.
            const std::lock_guard<std::mutex> lock{mutex_};
            is_running_ = false;
        }
        stop_requested_.notify_one();
        os_handler_.join();
    }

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
    /// This method continuously checks for terminated processes using the OSAL waitForProcessTermination method
    /// If a terminated process is found, it passes the exit status to the findTerminated method of SafeProcessMap,
    /// which matches it with the corresponding Component and notifies the termination handler. If no
    /// processes are terminating, it sleeps for a short duration to prevent CPU hogging. The sleep ends early when
    /// the OsHandler is destroyed.
    void run();

    /// @brief A reference to a SafeProcessMap that stores the mapping of processes to be managed.
    SafeProcessMap& safe_process_map_;

    /// @brief Indicates whether the os handler's thread is currently running.
    std::atomic_bool is_running_{true};

    /// @brief Protects the shutdown handshake between the destructor and the sleep in run().
    std::mutex mutex_;

    /// @brief Wakes the os handler's thread from its sleep between iterations when shutdown is requested.
    std::condition_variable stop_requested_;

    /// @brief Interface to wait for child process termination.
    score::os::SysWait& sys_wait_;

    /// @brief Duration to sleep between iterations when no process has terminated.
    const std::chrono::milliseconds loop_delay_;

    /// @brief Thread object to manage execution of the run method.
    std::thread os_handler_{&score::mw::lifecycle::internal::OsHandler::run, this};
};

}  // namespace score::mw::lifecycle::internal

#endif  /// OS_HANDLER_HPP_INCLUDED
