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
#include <signal.h>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <memory>

#include "tests/integration/lm_fast_shutdown/common.hpp"
#include "tests/utils/fixtures/activation.hpp"
#include "tests/utils/test_helper/gated_process.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>

using namespace score::mw::lifecycle;
using namespace lm_fast_shutdown;

// A fast shutdown during a recovery. restarting_component is killed, so the launch manager
// restarts it. The restarted instance is never released, so the recovery stays in progress.
// The launch manager must cancel the recovery and exit without stopping any process, also
// not the restarted instance of restarting_component.
using LmFastShutdownDuringRecovery = ActivationFixture;

TEST_F(LmFastShutdownDuringRecovery, ControlClient)
{
    ASSERT_TRUE(CleanAllGatedProcessFiles(kRestartingComponent));
    std::unique_ptr<ILmControl> client;
    const pid_t launch_manager = getppid();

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

    TEST_STEP("Activate recovery_run_target")
    {
        UnblockRunTargetActivation(kRestartingComponent);
        const auto result = client->activate_run_target("recovery_run_target", ActivationType::Queued);
        ASSERT_TRUE(result.has_value()) << result.error().Message();
        WaitForActivation(RunTargetActivationSource::kStateManagerRequest, "recovery_run_target");
    }

    TEST_STEP("Kill restarting_component, so that the launch manager restarts it")
    {
        // The restarted instance waits for a new release, so its recovery stays in progress.
        ASSERT_TRUE(std::filesystem::remove(gatedReleasePath(kRestartingComponent)));
        ASSERT_TRUE(std::filesystem::remove(gatedStartedPath(kRestartingComponent)));
        const pid_t first_instance = readPid(kRestartingComponent);
        ASSERT_GT(first_instance, 0);
        ASSERT_EQ(kill(first_instance, SIGKILL), 0);
        ASSERT_TRUE(wait_for_file(gatedStartedPath(kRestartingComponent))) << "restarting_component was not restarted";
    }

    TEST_STEP("Request fast shutdown while the recovery is in progress")
    {
        const auto result = client->lm_fast_shutdown();
        ASSERT_TRUE(result.has_value()) << result.error().Message();
    }

    TEST_STEP("Launch manager exits without stopping this process")
    {
        ASSERT_TRUE(waitUntilLaunchManagerExited(launch_manager, std::chrono::seconds{5}))
            << "The launch manager did not exit";
        EXPECT_FALSE(TestRunner::g_exit_requested.load()) << "The launch manager sent SIGTERM to this process";
    }
}

int main()
{
    ignoreSigpipe();
    TestRunner::Init();
    if (!writePidFile(kControlClient))
    {
        return EXIT_FAILURE;
    }
    const auto result = TestRunner::RunTests();
    // The launch manager has exited, so this process is not stopped by it: the test waits for this file instead.
    static_cast<void>(touch_file(kControlClientDone));
    return result;
}
