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
/*
 * ./fast_shutdown_process [--gated] [--ignore-sigterm]
 *
 * Runs until it is killed, as a process that the launch manager leaves running after a fast shutdown.
 * It records its PID in <PROCESSIDENTIFIER>.pid and creates <PROCESSIDENTIFIER>_sigterm if it receives SIGTERM, then
 * it exits. With --ignore-sigterm it keeps running after SIGTERM. With --gated it creates gatedStartedPath() when it
 * starts and reports running only once the test creates gatedReleasePath(), like the gated_process. Once the launch
 * manager has exited, it calls its client library again and then creates <PROCESSIDENTIFIER>_client_library_called.
 */
#include <fcntl.h>
#include <unistd.h>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>

#include "tests/integration/lm_fast_shutdown/common.hpp"
#include "tests/utils/test_helper/arg_parser.hpp"
#include "tests/utils/test_helper/gated_process.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include <score/mw/lifecycle/report_running.h>

namespace
{

/// @brief Report running only once the test creates gatedReleasePath().
struct GatedArg
{
    static constexpr std::string_view name = "--gated";
    using type = bool;
};

/// @brief Keep running after SIGTERM, so that the launch manager has to wait for the termination.
struct IgnoreSigtermArg
{
    static constexpr std::string_view name = "--ignore-sigterm";
    using type = bool;
};

/// @brief Set from the SIGTERM handler.
volatile std::sig_atomic_t g_sigterm_received = 0;
/// @brief Path of the file the SIGTERM handler creates. Set before the handler is installed.
std::string g_sigterm_file{};

/// @brief Creates the SIGTERM file with async-signal-safe calls only.
void sigtermHandler(int)
{
    const int fd = open(g_sigterm_file.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0)
    {
        static_cast<void>(close(fd));
    }
    g_sigterm_received = 1;
}

/// @brief Only records SIGTERM, with async-signal-safe calls only.
void recordSigtermHandler(int)
{
    const int fd = open(g_sigterm_file.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0)
    {
        static_cast<void>(close(fd));
    }
}

void log(const std::string_view component, const std::string_view message)
{
    std::cout << "[" << component << "]: " << message << std::endl;
}

}  // namespace

int main(int argc, char** argv)
{
    const auto [gated, ignore_sigterm] = score::mw::lifecycle::test::ParseArgs<GatedArg, IgnoreSigtermArg>(argc, argv);
    const char* const process_id = std::getenv("PROCESSIDENTIFIER");
    const std::string component{process_id != nullptr ? process_id : "fast_shutdown_process"};
    const pid_t launch_manager = getppid();

    lm_fast_shutdown::ignoreSigpipe();
    g_sigterm_file = lm_fast_shutdown::sigtermPath(component);
    std::signal(SIGTERM, ignore_sigterm ? recordSigtermHandler : sigtermHandler);
    if (!lm_fast_shutdown::writePidFile(component))
    {
        log(component, "Failed to write the PID file");
        return EXIT_FAILURE;
    }

    if (gated)
    {
        if (!touch_file(gatedStartedPath(component)))
        {
            log(component, "Failed to touch the start file");
            return EXIT_FAILURE;
        }
        log(component, "Wait for release");
        while ((g_sigterm_received == 0) && !std::filesystem::exists(gatedReleasePath(component)))
        {
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
    }

    if (g_sigterm_received == 0)
    {
        log(component, "Report running");
        score::mw::lifecycle::report_running();
    }

    bool client_library_called{false};
    while (g_sigterm_received == 0)
    {
        if (!client_library_called && lm_fast_shutdown::launchManagerExited(launch_manager))
        {
            // The launch manager has exited. Calling the client library again must neither crash nor block.
            log(component, "Launch manager exited, calling the client library");
            score::mw::lifecycle::report_running();
            client_library_called = static_cast<bool>(touch_file(lm_fast_shutdown::clientLibraryCalledPath(component)));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }

    log(component, "Received SIGTERM, exiting");
    return EXIT_SUCCESS;
}
