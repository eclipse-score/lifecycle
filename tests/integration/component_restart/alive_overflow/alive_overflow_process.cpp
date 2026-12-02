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
#include <gtest/gtest.h>

#include <unistd.h>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

#include "tests/integration/component_restart/alive_overflow/alive_overflow_files.hpp"
#include "tests/integration/component_restart/component_restart_files.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/alive.h>
#include <score/mw/lifecycle/report_running.h>

using namespace std::chrono_literals;

namespace
{
/// @brief Time between two alive notifications during normal reporting.
constexpr auto kAlivePeriod = 50ms;

/// @brief Number of alive notifications reported before the flood, so that the supervision is in state OK.
constexpr int kNormalReportsBeforeFlood = 20;

/// @brief Number of alive notifications reported without delay. Several times the capacity of the checkpoint
/// ring buffer in the shared memory (k_maxCheckpointBufferElements = 512), so the buffer overflows within one
/// evaluation cycle of the alive monitor.
constexpr int kFloodReports = 4 * 512;

std::string g_identifier;
int g_start_count = 0;

volatile std::sig_atomic_t g_exit_requested{0};

void sigterm_handler(int signal)
{
    static_cast<void>(signal);
    g_exit_requested = 1;
}

int read_start_count(const std::string& file_path)
{
    std::ifstream file{file_path};
    int count = 0;
    if (file >> count)
    {
        return count;
    }
    // file does not exist yet, first startup
    return 0;
}

void write_to_file(const std::string& file_path, const long value)
{
    std::ofstream file{file_path};
    file << value;
}

/// @return True once SIGTERM was received, either by the local handler or by the handler of TestRunner::Init().
bool exit_requested()
{
    return (g_exit_requested != 0) || TestRunner::g_exit_requested;
}

/// @brief Reports alive every kAlivePeriod until SIGTERM is received.
void report_alive_until_termination(const score::mw::lifecycle::Alive& alive)
{
    while (!exit_requested())
    {
        alive.ReportAlive();
        std::this_thread::sleep_for(kAlivePeriod);
    }
}
}  // namespace

TEST(ComponentRestart, AliveOverflowProcess)
{
    TEST_STEP("Verify the number of starts")
    {
        // Initial start (overflow), silent restart (stopped by the supervision), and this start.
        EXPECT_EQ(g_start_count, 3);
    }
}

/// Usage: alive_overflow_process <identifier>
///
/// Every start stores its pid in <identifier>.pid.
/// 1st start:  reports running, reports alive normally for a while, then floods the checkpoint ring buffer so
///             that it overflows. Afterwards it keeps reporting alive normally. It is expected to be killed by
///             the Launch Manager due to the alive supervision failure.
/// 2nd start:  reports running, creates <identifier>_silent_start, and never reports alive. With a working
///             alive supervision this start is killed within one reporting cycle. No report is written.
/// 3rd start:  reports running and reports alive normally until SIGTERM. Only this start writes the report
///             <identifier>.xml.
int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "Usage: " << argv[0] << " <identifier>" << std::endl;
        return EXIT_FAILURE;
    }
    g_identifier = argv[1];

    const std::string start_count_path = startCountPath(g_identifier);
    g_start_count = read_start_count(start_count_path) + 1;
    write_to_file(start_count_path, g_start_count);
    write_to_file(pidPath(g_identifier), static_cast<long>(getpid()));

    if (std::signal(SIGTERM, sigterm_handler) == SIG_ERR)
    {
        std::cerr << "Failed to register SIGTERM handler" << std::endl;
        return EXIT_FAILURE;
    }

    score::mw::lifecycle::Alive alive{"alive_overflow_process"};
    score::mw::lifecycle::report_running();

    if (g_start_count == 1)
    {
        for (int i = 0; i < kNormalReportsBeforeFlood; ++i)
        {
            alive.ReportAlive();
            std::this_thread::sleep_for(kAlivePeriod);
        }

        std::cout << g_identifier << " flooding the alive checkpoint buffer" << std::endl;
        for (int i = 0; i < kFloodReports; ++i)
        {
            alive.ReportAlive();
        }

        // Expected to be killed by the Launch Manager. If it is stopped with SIGTERM instead, no report is
        // written, so the test fails on the missing report.
        report_alive_until_termination(alive);
        return EXIT_FAILURE;
    }

    if (g_start_count == 2)
    {
        std::cout << g_identifier << " restarted after the overflow, not reporting alive" << std::endl;
        static_cast<void>(touch_file(silentStartPath(g_identifier)));

        // Expected to be killed by the Launch Manager due to too few alive notifications. If the supervision
        // does not work, this process runs until the Launch Manager shuts down and no report is written.
        while (!exit_requested())
        {
            std::this_thread::sleep_for(10ms);
        }
        return EXIT_FAILURE;
    }

    std::cout << g_identifier << " restarted after the supervision failure, reporting alive" << std::endl;
    if (!touch_file(restartedPath(g_identifier)))
    {
        std::cerr << "Failed to create " << restartedPath(g_identifier) << std::endl;
    }

    TestRunner::Init(g_identifier.c_str());
    const auto result = TestRunner::RunTests();
    report_alive_until_termination(alive);
    return result;
}
