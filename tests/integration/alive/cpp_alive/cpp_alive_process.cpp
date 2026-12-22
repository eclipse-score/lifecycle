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

#include <fcntl.h>
#include <unistd.h>

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>

#include "tests/utils/test_helper/arg_parser.hpp"
#include <score/mw/lifecycle/alive.h>
#include <score/mw/lifecycle/report_running.h>

namespace
{
using score::mw::lifecycle::test::ParseArgs;

struct Reports
{
    static constexpr std::string_view name = "--reports";
    using type = int;
    static constexpr type default_value = -1;  // negative: unlimited
};

struct PeriodMs
{
    static constexpr std::string_view name = "--period_ms";
    using type = int;
    static constexpr type default_value = 50;
};

struct SigtermFile
{
    static constexpr std::string_view name = "--sigterm_file";
    using type = std::string_view;
    static constexpr type default_value = "";  // empty: no file
};

struct CleanupFile
{
    static constexpr std::string_view name = "--cleanup_file";
    using type = std::string_view;
    static constexpr type default_value = "";  // empty: no file
};

volatile std::sig_atomic_t exit_requested{0};

/// @brief Path of the file the SIGTERM handler creates, nullptr for none. Set before the handler is installed.
const char* g_sigterm_file = nullptr;

void sigterm_handler(int signal)
{
    static_cast<void>(signal);
    if (g_sigterm_file != nullptr)
    {
        const int fd = open(g_sigterm_file, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0)
        {
            static_cast<void>(close(fd));
        }
    }
    exit_requested = 1;
}
}  // namespace

/// @brief Reports running, then reports alive every 50ms.
///        optional argument "--reports=<n>": only the first <n> alive
///        notifications are reported.
///        optional argument "--period_ms=<ms>": time between two alive
///        notifications (default 50).
///        optional argument "--sigterm_file=<path>": file created when
///        SIGTERM is received, to tell whether the process was notified.
///        optional argument "--cleanup_file=<path>": file created by the
///        cleanup after the main loop, to tell whether the process could
///        clean up before it terminated.
int main(int argc, char** argv)
{
    auto [remaining_reports, period_ms, sigterm_file, cleanup_file] =
        ParseArgs<Reports, PeriodMs, SigtermFile, CleanupFile>(argc, argv);

    if (!sigterm_file.empty())
    {
        // Points into argv, so it is null-terminated.
        g_sigterm_file = sigterm_file.data();
    }

    if (std::signal(SIGTERM, sigterm_handler) == SIG_ERR)
    {
        std::cerr << "Failed to register SIGTERM handler" << std::endl;
        return EXIT_FAILURE;
    }

    score::mw::lifecycle::Alive alive{"cpp_alive_process"};
    score::mw::lifecycle::report_running();

    while (exit_requested == 0)
    {
        if (remaining_reports != 0)
        {
            alive.ReportAlive();
            if (remaining_reports > 0)
            {
                --remaining_reports;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(period_ms));
    }

    // Cleanup: only reached when the process is allowed to terminate on its own.
    if (!cleanup_file.empty())
    {
        const std::ofstream cleanup_marker{std::string{cleanup_file}};
    }
    return EXIT_SUCCESS;
}
