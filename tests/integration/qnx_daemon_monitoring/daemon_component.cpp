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

/// @file daemon_component.cpp
/// @brief Test component that detaches from the Launch Manager with procmgr_daemon() at the start of main(), like a
///        QNX daemon, then stores its pid and reports running.
///
/// Usage: daemon_component [abort|exit]
///  - Without argument, it runs until it is stopped (SIGTERM) or killed.
///  - With "abort" or "exit", it waits for the control client to create daemon_crash_trigger_file and then crashes
///    with std::abort() (SIGABRT), or exits with EXIT_FAILURE.

#include <unistd.h>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string_view>
#include <thread>

#include "tests/integration/qnx_daemon_monitoring/daemon_utils.hpp"
#include <score/mw/lifecycle/report_running.h>

int main(int argc, char** argv)
{
    const std::string_view crash_mode = (argc > 1) ? std::string_view{argv[1]} : std::string_view{};
    if (!crash_mode.empty() && (crash_mode != "abort") && (crash_mode != "exit"))
    {
        std::cerr << "Unknown argument '" << crash_mode << "', expected 'abort' or 'exit'" << std::endl;
        return EXIT_FAILURE;
    }

    // Detach before reporting running, like a daemon that daemonizes first thing in main(). The Launch Manager
    // must neither report us as terminated now nor fail our activation.
    if (!daemonize())
    {
        std::cerr << "procmgr_daemon() failed" << std::endl;
        return EXIT_FAILURE;
    }

    if (!write_pid_file(daemon_pid_file))
    {
        std::cerr << "Failed to write the pid file" << std::endl;
        return EXIT_FAILURE;
    }

    score::mw::lifecycle::report_running();

    if (crash_mode.empty())
    {
        // Run until the Launch Manager stops us with SIGTERM or the control client kills us.
        for (;;)
        {
            pause();
        }
    }

    while (!std::filesystem::exists(daemon_crash_trigger_file))
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    std::cout << "Daemon crashing (" << crash_mode << ")..." << std::endl;
    if (crash_mode == "exit")
    {
        std::exit(EXIT_FAILURE);
    }
    std::abort();
}
