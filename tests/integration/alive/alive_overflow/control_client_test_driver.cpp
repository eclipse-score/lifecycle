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

#include <sys/types.h>
#include <signal.h>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "tests/integration/alive/alive_overflow/alive_overflow_files.hpp"
#include "tests/utils/fixtures/activation.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>

/// @file
/// @warning this control client requires the following configuration:
///   - An initial Run Target "Startup" containing "control_client_test_driver" and the component "overflowing"
///   - "overflowing" runs alive_overflow_process, is supervised and has the restart recovery action
///   - A fallback Run Target that fails the test

using namespace score::mw::lifecycle;
using namespace std::chrono_literals;

namespace
{
/// @brief Start count of the instance which is expected to stop reporting on purpose
int g_expected_stopped_start_count{2};

int readInt(const std::string& path)
{
    std::ifstream file{path};
    int value{0};
    if (file >> value)
    {
        return value;
    }
    return 0;
}

bool isRunning(const pid_t pid)
{
    return (kill(pid, 0) == 0) || (errno != ESRCH);
}

/// @brief Polls `condition` until it is true or `timeout` elapsed
bool waitUntil(const std::function<bool()>& condition, const std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!condition())
    {
        if (std::chrono::steady_clock::now() >= deadline)
        {
            return false;
        }
        std::this_thread::sleep_for(10ms);
    }
    return true;
}
}  // namespace

using AliveOverflow = ActivationFixture;

TEST_F(AliveOverflow, ControlClientTestDriver)
{
    const std::string start_count_path = startCountPath(kOverflowing);
    const std::string reporting_path = reportingPath(kOverflowing);
    const std::string stopped_path = stoppedReportingPath(kOverflowing);

    std::unique_ptr<ILmControl> client;

    TEST_STEP("Initialize client")
    {
        auto maybe_client = InitializeClient();
        ASSERT_TRUE(maybe_client.has_value()) << maybe_client.error().Message();
        client = std::move(maybe_client).value();
    }

    TEST_STEP("Report running")
    {
        report_running();
    }

    TEST_STEP("Callback for Run Target Startup")
    {
        WaitForActivation(RunTargetActivationSource::kInitialActivation, "Startup");
    }

    int stopped_start_count{0};
    pid_t stopped_pid{-1};
    TEST_STEP("Wait for an instance to stop reporting alive indications")
    {
        const bool stopped = waitUntil(
            [&stopped_path]() {
                return std::ifstream{stopped_path}.good();
            },
            15s);
        ASSERT_TRUE(stopped) << "No instance stopped reporting within the timeout. Started: "
                             << readInt(start_count_path) << ", last reporting start: " << readInt(reporting_path);

        std::ifstream file{stopped_path};
        ASSERT_TRUE(file >> stopped_start_count >> stopped_pid) << "Could not parse " << stopped_path;
        EXPECT_EQ(stopped_start_count, g_expected_stopped_start_count);
    }

    TEST_STEP("Verify the instance which stopped reporting is supervised, i.e. it is killed and restarted")
    {
        EXPECT_TRUE(waitUntil(
            [stopped_pid]() {
                return !isRunning(stopped_pid);
            },
            5s))
            << "Instance " << stopped_pid << " which stopped reporting was not stopped";

        const int next_start_count = stopped_start_count + 1;
        EXPECT_TRUE(waitUntil(
            [&reporting_path, next_start_count]() {
                return readInt(reporting_path) >= next_start_count;
            },
            5s))
            << "Instance was not restarted, started: " << readInt(start_count_path);
    }

    TEST_STEP("Verify the last instance stays running and the Run Target Startup stays active")
    {
        const int start_count = readInt(start_count_path);
        EXPECT_EQ(start_count, stopped_start_count + 1);
        const pid_t pid = static_cast<pid_t>(readInt(pidPath(kOverflowing)));

        expect_no_events(2s);

        EXPECT_EQ(readInt(start_count_path), start_count) << "The last instance was restarted";
        EXPECT_TRUE(isRunning(pid)) << "The last instance " << pid << " is not running";

        const auto result = client->get_active_run_target();
        ASSERT_TRUE(result.has_value()) << result.error().Message();
        EXPECT_EQ(result.value(), "Startup");
    }
}

/// Usage: control_client_test_driver [expected_stopped_start_count]
int main(int argc, char** argv)
{
    if (argc > 1)
    {
        g_expected_stopped_start_count = std::atoi(argv[1]);
    }
    TestRunner::Init();
    const auto result = TestRunner::RunTests();
    TestRunner::EndTest();
    TestRunner::WaitForTermination();
    return result;
}
