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
///   - "overflowing" runs alive_overflow_process in a mode that floods its checkpoint ring buffer whenever it runs,
///     is supervised, has the restart recovery action and depends on "control_client_test_driver"
///   - A fallback Run Target that fails the test

using namespace score::mw::lifecycle;
using namespace std::chrono_literals;

namespace
{
/// @brief Number of instances which are verified to be killed
constexpr int kVerifiedInstances{5};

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
        std::this_thread::sleep_for(1ms);
    }
    return true;
}
}  // namespace

using AliveOverflowAlways = ActivationFixture;

TEST_F(AliveOverflowAlways, ControlClientTestDriver)
{
    const std::string start_count_path = startCountPath(kOverflowing);
    const std::string reporting_path = reportingPath(kOverflowing);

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

    for (int start_count = 1; start_count <= kVerifiedInstances; ++start_count)
    {
        TEST_STEP("Verify that flooding instance " + std::to_string(start_count) + " is killed")
        {
            ASSERT_TRUE(waitUntil(
                [&reporting_path, start_count]() {
                    return readInt(reporting_path) >= start_count;
                },
                5s))
                << "Instance " << start_count << " did not report running, started: " << readInt(start_count_path);

            const pid_t pid = static_cast<pid_t>(readInt(pidPath(kOverflowing)));
            ASSERT_GT(pid, 0);
            EXPECT_TRUE(waitUntil(
                [pid]() {
                    return !isRunning(pid);
                },
                3s))
                << "Flooding instance " << pid << " was not killed";
        }
    }

    TEST_STEP("Verify the Launch Manager keeps restarting the component and the Run Target Startup stays active")
    {
        expect_no_events(500ms);
        EXPECT_GT(readInt(start_count_path), kVerifiedInstances);

        const auto result = client->get_active_run_target();
        ASSERT_TRUE(result.has_value()) << result.error().Message();
        EXPECT_EQ(result.value(), "Startup");
    }
}

int main()
{
    TestRunner::Init();
    const auto result = TestRunner::RunTests();
    TestRunner::EndTest();
    TestRunner::WaitForTermination();
    return result;
}
