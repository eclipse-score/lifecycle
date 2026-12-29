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
 * ./exiting_process [--report-running] [--ready-file <path>]
 *
 * Becomes ready for its ready condition, then exits with status 0 once exitTriggerPath(PROCESSIDENTIFIER) exists.
 * --report-running reports kRunning (ready condition running_reported).
 * --ready-file creates the given file (ready condition file_state).
 * Right before the exit it creates exitingPath(PROCESSIDENTIFIER). On SIGTERM it exits with status 0 as well.
 */
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>

#include "tests/integration/clean_exit_allowed_flag/exiting_components.hpp"
#include "tests/utils/test_helper/arg_parser.hpp"
#include <score/mw/lifecycle/report_running.h>

namespace
{
using score::mw::lifecycle::test::ParseArgs;

struct ReportRunningArg
{
    static constexpr std::string_view name = "--report-running";
    using type = bool;
};

struct ReadyFileArg
{
    static constexpr std::string_view name = "--ready-file";
    using type = std::string_view;
    static constexpr type default_value{};
};

constexpr std::chrono::milliseconds kPollInterval{10};

volatile std::sig_atomic_t exit_requested{false};

void signal_handler(int)
{
    exit_requested = true;
}

bool create_file(const std::string& path)
{
    std::ofstream file{path};
    return file.good();
}
}  // namespace

int main(int argc, char** argv)
{
    const auto [report_running, ready_file] = ParseArgs<ReportRunningArg, ReadyFileArg>(argc, argv);

    const char* const process_id = std::getenv("PROCESSIDENTIFIER");
    if (process_id == nullptr)
    {
        std::cerr << "PROCESSIDENTIFIER is not set" << std::endl;
        return EXIT_FAILURE;
    }
    const std::string component{process_id};

    std::signal(SIGTERM, signal_handler);

    if (!ready_file.empty() && !create_file(std::string{ready_file}))
    {
        std::cerr << "Failed to create " << ready_file << std::endl;
        return EXIT_FAILURE;
    }
    if (report_running)
    {
        score::mw::lifecycle::report_running();
    }

    const std::string exit_trigger = clean_exit_allowed_flag::exitTriggerPath(component);
    while (!exit_requested)
    {
        if (std::filesystem::exists(exit_trigger))
        {
            std::cout << "[" << component << "]: exiting with status 0" << std::endl;
            static_cast<void>(create_file(clean_exit_allowed_flag::exitingPath(component)));
            return EXIT_SUCCESS;
        }
        std::this_thread::sleep_for(kPollInterval);
    }
    return EXIT_SUCCESS;
}
