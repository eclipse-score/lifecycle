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
#include <string_view>
#include <thread>

#include "tests/integration/component_restart/alive_overflow/alive_overflow_files.hpp"
#include "tests/integration/component_restart/component_restart_files.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>

using namespace score::mw::lifecycle;
using namespace std::chrono_literals;

namespace
{
/// @brief Time until the initial start has flooded its buffer and was restarted.
constexpr auto kOverflowRestartTimeout = 10s;

/// @brief Time the silent restart is given to be stopped by the alive supervision. The reporting cycle is
/// 200ms and failed_cycles_tolerance is 0, so a working supervision fails after ~200ms. 2s gives ample margin.
constexpr auto kSupervisionFailureTimeout = 2s;

/// @brief Time until the component has been restarted after the supervision failure of the silent restart.
/// The component may be restarted repeatedly afterwards, as the checkpoint buffer stays in overflow.
constexpr auto kSecondRestartTimeout = 5s;

constexpr auto kPollInterval = 10ms;

/// @return The pid stored by the component `component`, or -1 if it could not be read.
pid_t read_pid(const std::string_view component)
{
    std::ifstream file{pidPath(component)};
    pid_t pid{-1};
    if (!(file >> pid))
    {
        return -1;
    }
    return pid;
}

/// @return True if the process `pid` does no longer exist. The Launch Manager reaps its children, so a
/// terminated process does not linger as a zombie.
bool is_terminated(const pid_t pid)
{
    return (kill(pid, 0) != 0) && (errno == ESRCH);
}

/// @brief Fails the test if the active Run Target is not "Startup".
void expect_startup_active(ILmControl& client)
{
    const auto result = client.get_active_run_target();
    ASSERT_TRUE(result.has_value()) << result.error().Message();
    ASSERT_EQ(result.value(), "Startup");
}
}  // namespace

TEST(ComponentRestart, AliveOverflowControlClientTestDriver)
{
    ASSERT_TRUE(check_clean({kRecoveryVerifiedFile, silentStartPath(kOverflowing), restartedPath(kOverflowing)}));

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

    pid_t silent_pid{-1};
    TEST_STEP("Verify the component is restarted after the alive checkpoint buffer overflow")
    {
        ASSERT_TRUE(wait_for_file(silentStartPath(kOverflowing), kOverflowRestartTimeout))
            << "Component was not restarted after flooding its alive checkpoint buffer";
        silent_pid = read_pid(kOverflowing);
        ASSERT_GT(silent_pid, 0) << "Could not read pid of " << kOverflowing;
        expect_startup_active(*client);
    }

    TEST_STEP("Verify the restarted process is not left running without alive supervision")
    {
        const auto deadline = std::chrono::steady_clock::now() + kSupervisionFailureTimeout;
        while (!is_terminated(silent_pid) && (std::chrono::steady_clock::now() < deadline))
        {
            expect_startup_active(*client);
            std::this_thread::sleep_for(kPollInterval);
        }

        ASSERT_TRUE(is_terminated(silent_pid))
            << "The process restarted after the alive checkpoint buffer overflow was not stopped although it does "
               "not report alive, i.e. it runs without alive supervision";
        // Note: the process may be stopped either due to too few alive notifications or because the overflow
        // is reported again after the restart. Both are acceptable, as long as it is not left unsupervised.
    }

    TEST_STEP("Verify the component is restarted again after the supervision failure")
    {
        ASSERT_TRUE(wait_for_file(restartedPath(kOverflowing), kSecondRestartTimeout))
            << "Component was not restarted after the alive supervision failure";
        const auto pid = read_pid(kOverflowing);
        ASSERT_GT(pid, 0) << "Could not read pid of " << kOverflowing;
        EXPECT_NE(pid, silent_pid);
        expect_startup_active(*client);
    }

    // A switch to the fallback Run Target starts fail_test, which fails the test.
    TEST_STEP("Signal that the recovery has been verified")
    {
        ASSERT_TRUE(touch_file(kRecoveryVerifiedFile));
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
