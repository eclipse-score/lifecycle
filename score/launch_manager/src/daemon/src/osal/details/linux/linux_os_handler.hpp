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

#ifndef LINUX_OS_HANDLER_HPP_INCLUDED
#define LINUX_OS_HANDLER_HPP_INCLUDED

#include <atomic>
#include <chrono>
#include <memory>

#include "score/mw/launch_manager/osal/ios_handler.hpp"
#include "score/mw/launch_manager/osal/process_termination_listener.hpp"
#include "score/os/sys_wait.h"
#include <score/jthread.hpp>

namespace score::mw::lifecycle::internal::osal
{

/// @brief Delay duration between successive iterations of the OsHandler's main loop when no processes are terminating.
/// This constant prevents the OsHandler from consuming excessive CPU resources by sleeping for a specified duration
/// if no processes are detected to be terminating.
constexpr std::chrono::milliseconds OS_HANDLER_LOOP_DELAY{100};  // TODO - Define actual delay value

/// @brief The LinuxOsHandler class notifies an IProcessTerminationListener when a child process terminates.
/// The listener is responsible for handling process termination.
/// The LinuxOsHandler runs as a separate thread, usually initiated by the process group manager.
/// There will only be one instance of LinuxOsHandler during the Launch Manager's lifetime.
class LinuxOsHandler final : public IOsHandler
{
  public:
    /// @brief Creates a LinuxOsHandler and starts its execution thread.
    /// Production code uses IOsHandler::create(). This overload allows to inject a mock for testing.
    /// @param listener A reference to the listener that is notified about terminated child processes.
    /// @param sys_wait A reference to a score::os::SysWait instance used to wait for child process termination.
    ///        Defaults to the production singleton. A mock can be injected for testing.
    /// @return The running LinuxOsHandler. Never nullptr.
    static std::unique_ptr<LinuxOsHandler> create(
        IProcessTerminationListener& listener,
        score::os::SysWait& sys_wait = score::os::SysWait::instance())
    {
        // The constructor is private, so std::make_unique cannot be used.
        return std::unique_ptr<LinuxOsHandler>{new LinuxOsHandler(listener, sys_wait)};
    }

    /// @brief Stops and and destroy the execution of the OsHandler's thread by setting the is_running_ flag to false,
    /// allowing the thread to exit its main loop and then joining the thread to ensure proper termination.
    ~LinuxOsHandler() override
    {
        is_running_ = false;
        os_handler_.join();
    }

    // Rule of five
    /// @brief No copy constructor needed.
    LinuxOsHandler(const LinuxOsHandler&) = delete;

    /// @brief No copy assignment operator needed.
    LinuxOsHandler& operator=(const LinuxOsHandler&) = delete;

    /// @brief No move constructor needed.
    LinuxOsHandler(LinuxOsHandler&&) = delete;

    /// @brief No move assignment operator needed.
    LinuxOsHandler& operator=(LinuxOsHandler&&) = delete;

  private:
    /// @brief Constructs a LinuxOsHandler with a process termination listener and SysWait interface.
    /// This constructor initializes the LinuxOsHandler, starts its execution thread, and prepares it to handle process
    /// terminations.
    LinuxOsHandler(IProcessTerminationListener& listener, score::os::SysWait& sys_wait)
        : listener_(listener), sys_wait_(sys_wait)
    {
    }

    /// @brief Main run function for the os handler's thread.
    /// This method continuously checks for terminated processes using the OSAL waitForProcessTermination method
    /// If a terminated process is found, it passes the exit status to the onProcessTerminated method of the listener,
    /// which matches it with the corresponding Component and notifies the termination handler. If no
    /// processes are terminating, it sleeps for a short duration to prevent CPU hogging.
    void run();

    /// @brief A reference to the listener that is notified about terminated child processes.
    IProcessTerminationListener& listener_;

    /// @brief Indicates whether the os handler's thread is currently running.
    std::atomic_bool is_running_{true};

    /// @brief Interface to wait for child process termination.
    score::os::SysWait& sys_wait_;

    /// @brief Thread object to manage execution of the run method.
    score::cpp::jthread os_handler_{score::cpp::jthread::name_hint{"os_handler"}, &LinuxOsHandler::run, this};
};

}  // namespace score::mw::lifecycle::internal::osal

#endif  /// LINUX_OS_HANDLER_HPP_INCLUDED
