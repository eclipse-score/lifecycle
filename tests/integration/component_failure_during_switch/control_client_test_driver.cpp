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
#include <memory>
#include <string>
#include <thread>

#include "tests/integration/component_failure_during_switch/component_failure_files.hpp"
#include "tests/utils/fixtures/activation.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>

using namespace score::mw::lifecycle;

using ComponentFailureDuringSwitch = ActivationFixture;

namespace
{
/// @brief Maximum time from the crash to the activation of the fallback Run Target. It is well below the
/// ready and transition timeouts of 30 s in config.json, so a fallback caused by a timeout fails the test.
constexpr std::chrono::milliseconds kFallbackTimeout{5000};

/// @brief Maximum time for the launch manager to reap a killed component.
constexpr std::chrono::milliseconds kReapTimeout{5000};

/// @return The pid stored in pidFile(component), or -1 if it could not be read.
pid_t readPid(const std::string_view component)
{
    const long pid = readNumber(pidFile(component));
    return pid > 0 ? static_cast<pid_t>(pid) : -1;
}

/// @brief Waits until the killed process `pid` has been reaped by the launch manager, its parent. Until then the
/// pid still exists as a zombie. Reaping happens right before the launch manager handles the termination.
testing::AssertionResult waitUntilReaped(const pid_t pid)
{
    const auto deadline = std::chrono::steady_clock::now() + kReapTimeout;
    while (std::chrono::steady_clock::now() < deadline)
    {
        if ((kill(pid, 0) != 0) && (errno == ESRCH))
        {
            return testing::AssertionSuccess();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    return testing::AssertionFailure() << "pid " << pid << " was not reaped within " << kReapTimeout.count() << " ms";
}
}  // namespace

TEST_F(ComponentFailureDuringSwitch, ControlClientTestDriver)
{
    ASSERT_TRUE(CleanAllGatedProcessFiles(kGatedComponent));
    // The other components depend on the control client, so they are started after this check.
    const std::string crashing_component_pid_file = pidFile(kCrashingComponent);
    const std::string crashing_unneeded_pid_file = pidFile(kCrashingUnneeded);
    const std::string slow_stopping_pid_file = pidFile(kSlowStopping);
    const std::string slow_stopping_terminating_file = terminatingFile(kSlowStopping);
    ASSERT_TRUE(check_clean(
        {crashing_component_pid_file,
         crashing_unneeded_pid_file,
         slow_stopping_pid_file,
         slow_stopping_terminating_file}));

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

    pid_t crashing_component_pid{-1};
    pid_t crashing_unneeded_pid{-1};
    pid_t slow_stopping_pid{-1};
    TEST_STEP("Read the pids of the crashing and the slow stopping components")
    {
        ASSERT_TRUE(wait_for_files({crashing_component_pid_file, crashing_unneeded_pid_file, slow_stopping_pid_file}));
        crashing_component_pid = readPid(kCrashingComponent);
        crashing_unneeded_pid = readPid(kCrashingUnneeded);
        slow_stopping_pid = readPid(kSlowStopping);
        ASSERT_GT(crashing_component_pid, 0) << "Could not read " << crashing_component_pid_file;
        ASSERT_GT(crashing_unneeded_pid, 0) << "Could not read " << crashing_unneeded_pid_file;
        ASSERT_GT(slow_stopping_pid, 0) << "Could not read " << slow_stopping_pid_file;
    }

    TEST_STEP("Start the transition to the switch target, kept stopping by the slow stopping component")
    {
        const auto result = client->activate_run_target("switch_target", ActivationType::Forced);
        ASSERT_TRUE(result.has_value()) << result.error().Message();
        ASSERT_TRUE(wait_for_file(slow_stopping_terminating_file));
    }

    TEST_STEP("Kill the component not needed by the switch target while it is still running during the transition")
    {
        // slow_stopping depends on crashing_unneeded, so crashing_unneeded is only stopped after slow_stopping.
        ASSERT_EQ(kill(crashing_unneeded_pid, SIGKILL), 0) << "Failed to kill pid " << crashing_unneeded_pid;
        // Ensures the termination is handled while the transition is still in progress.
        ASSERT_TRUE(waitUntilReaped(crashing_unneeded_pid));
    }

    TEST_STEP("Release the slow stopping component, the transition continues and starts the gated component")
    {
        ASSERT_EQ(kill(slow_stopping_pid, SIGKILL), 0) << "Failed to kill pid " << slow_stopping_pid;
        // Had the crash of crashing_unneeded aborted the transition, the gated component would not be started.
        ASSERT_TRUE(wait_for_file(gatedStartedPath(kGatedComponent), kFallbackTimeout));
        ASSERT_TRUE(wait_for_activation_in_progress(*client));
    }

    TEST_STEP("Kill the component needed by the switch target during the transition")
    {
        ASSERT_EQ(kill(crashing_component_pid, SIGKILL), 0) << "Failed to kill pid " << crashing_component_pid;
    }

    TEST_STEP("Callback for Run Target fallback")
    {
        wait_for_activation(
            [](RunTargetActivationSource source, RunTargetName target) {
                EXPECT_EQ(source, RunTargetActivationSource::kRecoveryAction);
                EXPECT_EQ(target, "fallback_run_target");
            },
            kFallbackTimeout);
    }

    TEST_STEP("The transition was aborted and the gated component stopped")
    {
        ASSERT_NO_FATAL_FAILURE(WaitForGatedProcessExit(kGatedComponent));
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
