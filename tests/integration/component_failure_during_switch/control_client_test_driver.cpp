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
#include <chrono>
#include <csignal>
#include <memory>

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
}  // namespace

TEST_F(ComponentFailureDuringSwitch, ControlClientTestDriver)
{
    ASSERT_TRUE(CleanAllGatedProcessFiles(kGatedComponent));
    // crashing_component depends on the control client, so it is started after this check.
    ASSERT_TRUE(check_clean({kPidFile}));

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

    pid_t pid{-1};
    TEST_STEP("Read the pid of the crashing component")
    {
        pid = static_cast<pid_t>(readNumber(kPidFile));
        ASSERT_GT(pid, 0) << "Could not read " << kPidFile;
    }

    TEST_STEP("Start the transition to the switch target, kept in progress by the gated component")
    {
        ASSERT_NO_FATAL_FAILURE(BlockRunTargetActivation(*client, "switch_target", kGatedComponent));
    }

    TEST_STEP("Kill the crashing component during the transition")
    {
        ASSERT_EQ(kill(pid, SIGKILL), 0) << "Failed to kill pid " << pid;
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
