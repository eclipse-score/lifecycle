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

#include "common.hpp"
#include "tests/utils/test_helper/arg_parser.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include <fcntl.h>
#include <gtest/gtest.h>
#include <score/mw/lifecycle/report_running.h>
#include <unistd.h>
#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <thread>

namespace
{

/// @brief The mode the process runs in, one of the `ModeFiles::mode` in common.hpp.
struct ModeArg
{
    static constexpr std::string_view name = "--mode";
    using type = std::string_view;
    static constexpr type default_value = "";
};

/// @brief Set from the SIGTERM handler, in the graceful mode the main loop then terminates the process.
volatile std::sig_atomic_t g_terminate_requested = 0;

/// @brief Path of the file the SIGTERM handler creates. Set before the handler is installed.
const char* g_sigterm_received_file = nullptr;

/// @brief Whether a SIGTERM makes the process terminate by itself.
bool g_terminates_on_sigterm = false;

/// @brief SIGTERM handler installed by the process under test.
void shutdownSignalHandler(int /*signum*/)
{
    const int fd = open(g_sigterm_received_file, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0)
    {
        static_cast<void>(close(fd));
    }

    if (g_terminates_on_sigterm)
    {
        g_terminate_requested = 1;
    }
}

/// @brief Returns the files of the mode with the given name.
const ModeFiles& getMode(const std::string_view name)
{
    const auto it = std::find_if(kAllModes.begin(), kAllModes.end(), [name](const ModeFiles& candidate) {
        return candidate.name == name;
    });
    if (it == kAllModes.end())
    {
        std::cerr << "Couldn't find the mode from the given param" << std::endl;
        std::cerr << "given mode needs to match ones defined in common.hpp" << std::endl;
        std::exit(EXIT_FAILURE);
    }
    return *it;
}

}  // namespace

int main(int argc, char** argv)
{
    const auto [mode] = score::mw::lifecycle::test::ParseArgs<ModeArg>(argc, argv);
    const ModeFiles& files = getMode(mode);

    if (!check_clean({files.pid, files.sigterm_received, files.exited_gracefully}, CleanMode::kRemove))
    {
        return EXIT_FAILURE;
    }

    // record the PID before reporting running so that later we can verify
    // termination
    {
        const pid_t pid = getpid();
        std::ofstream pid_file{std::string{files.pid}, std::ios::binary};
        if (!pid_file.write(reinterpret_cast<const char*>(&pid), sizeof(pid)))
        {
            return EXIT_FAILURE;
        }
    }

    g_sigterm_received_file = files.sigterm_received.data();
    g_terminates_on_sigterm = (files.name == kGraceful.name);
    signal(SIGTERM, shutdownSignalHandler);

    score::mw::lifecycle::report_running();

    while (g_terminate_requested == 0)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    // Only reached in the graceful mode. Created last, so its existence proves the process exited by itself.
    std::ofstream{std::string{files.exited_gracefully}}.put('x');
    return EXIT_SUCCESS;
}
