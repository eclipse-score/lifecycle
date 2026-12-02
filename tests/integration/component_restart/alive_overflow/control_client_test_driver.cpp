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
#include <cerrno>
#include <chrono>
#include <csignal>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <thread>

#include "tests/integration/component_restart/component_restart_files.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>

using namespace score::mw::lifecycle;
using namespace std::chrono_literals;

namespace
{
/// @brief Identifier of the component that overflows its alive checkpoint buffer.
constexpr std::string_view kOverflowing = "overflowing";

/// @brief Must match activation_retry_attempts of the component in the configuration.
constexpr long kRetryAttempts = 1;

/// @brief Time until the initial start has flooded its buffer and the recovery has failed.
constexpr auto kFallbackTimeout = 15s;

/// @brief Time a process is given to terminate after the fallback Run Target was activated.
constexpr auto kProcessExitTimeout = 5s;

/// @return The number stored in `file_path`, or -1 if it could not be read.
long read_value(const std::string& file_path)
{
    std::ifstream file{file_path};
    long value{-1};
    if (!(file >> value))
    {
        return -1;
    }
    return value;
}

/// @return True if the process `pid` has terminated within `timeout`.
bool wait_for_process_exit(const pid_t pid, const std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while ((kill(pid, 0) == 0) || (errno != ESRCH))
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

TEST(ComponentRestart, AliveOverflowControlClientTestDriver)
{
    std::unique_ptr<ILmControl> client;

    TEST_STEP("Create client")
    {
        auto client_result = ILmControl::Create("StateManager/LaunchManager/Instance");
        ASSERT_TRUE(client_result.has_value()) << client_result.error().Message();
        client = std::move(client_result).value();
    }

    TEST_STEP("Register callback")
    {
        const auto result = client->register_run_target_activation_callback(push_event);
        ASSERT_TRUE(result.has_value());
    }

    TEST_STEP("Wait for client connection")
    {
        ASSERT_TRUE(client->wait_for_connection().has_value());
    }

    TEST_STEP("Report running")
    {
        report_running();
    }

    pop_event([](RunTargetActivationSource source, RunTargetName target) {
        TEST_STEP("Callback for Run Target Startup")
        {
            EXPECT_EQ(source, RunTargetActivationSource::kInitialActivation);
            EXPECT_EQ(target, "Startup");
        }
    });

    pop_event(
        [](RunTargetActivationSource source, RunTargetName target) {
            TEST_STEP("Callback for the fallback Run Target, as the restart of the overflowing component fails")
            {
                EXPECT_EQ(source, RunTargetActivationSource::kRecoveryAction);
                EXPECT_EQ(target, "fallback_run_target");
            }
        },
        kFallbackTimeout);

    TEST_STEP("Verify the fallback Run Target is active")
    {
        const auto result = client->get_active_run_target();
        ASSERT_TRUE(result.has_value()) << result.error().Message();
        EXPECT_EQ(result.value(), "fallback_run_target");
    }

    TEST_STEP("Verify the overflowing component was restarted exactly its retry budget")
    {
        // One initial start plus activation_retry_attempts + 1 restart attempts, all of them refused.
        EXPECT_EQ(read_value(startCountPath(kOverflowing)), 1 + kRetryAttempts + 1);
    }

    TEST_STEP("Verify no process of the overflowing component is left running without alive supervision")
    {
        const auto pid = static_cast<pid_t>(read_value(pidPath(kOverflowing)));
        ASSERT_GT(pid, 0) << "Could not read pid of " << kOverflowing;
        EXPECT_TRUE(wait_for_process_exit(pid, kProcessExitTimeout))
            << "The last started process of the overflowing component is still running";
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
