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
#include <filesystem>
#include <memory>

#include "tests/integration/qnx_daemon_monitoring/daemon_utils.hpp"
#include "tests/utils/fixtures/activation.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>

// Given a configuration with:
//   - An initial Run Target "Startup" containing "control_client_test_driver"
//   - A Run Target "rt_daemon" additionally containing "daemon_component", which calls procmgr_daemon()
//   - A fallback Run Target that touches the fallback file

using namespace score::mw::lifecycle;

using DaemonTracking = ActivationFixture;

namespace
{
/// @brief Upper bound for stopping the daemon by a Run Target switch. Well below the shutdown_timeout_ms of the
/// daemon_component (10 s): a stop that takes longer means the Launch Manager did not observe the termination after
/// SIGTERM and stopped the daemon forcefully.
constexpr std::chrono::seconds kMaxStopDuration{5};

/// @return The pid of the running daemon component, once it has written its pid file.
pid_t wait_for_daemon_pid()
{
    EXPECT_TRUE(wait_for_file(daemon_pid_file));
    return read_pid_file(daemon_pid_file);
}
}  // namespace

TEST_F(DaemonTracking, ControlClientTestDriver)
{
    ASSERT_TRUE(check_clean({fallback_file, daemon_pid_file}));

    std::unique_ptr<ILmControl> client;
    pid_t daemon_pid = -1;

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

    TEST_STEP("Activate the Run Target with the daemon")
    {
        // The daemon calls procmgr_daemon() before it creates its pid file, the file of its file_state ready
        // condition. The activation only completes if the Launch Manager does not take the "exited" wait record left
        // by procmgr_daemon() for a termination.
        const auto result = client->activate_run_target("rt_daemon", ActivationType::Forced);
        EXPECT_TRUE(result.has_value()) << result.error().Message();
        WaitForActivation(RunTargetActivationSource::kStateManagerRequest, "rt_daemon");
    }

    TEST_STEP("The daemon keeps running and no recovery is started")
    {
        daemon_pid = wait_for_daemon_pid();
        ASSERT_GT(daemon_pid, 0) << "Could not read the pid of the daemon";

        expect_no_events(std::chrono::seconds(2));
        EXPECT_TRUE(process_exists(daemon_pid)) << "The daemon is not running anymore";
        EXPECT_FALSE(std::filesystem::exists(fallback_file)) << "The fallback Run Target was activated";
    }

    TEST_STEP("Switching to a Run Target without the daemon stops it")
    {
        ASSERT_TRUE(check_clean({daemon_pid_file}, false));
        const auto start = std::chrono::steady_clock::now();
        const auto result = client->activate_run_target("Startup", ActivationType::Forced);
        EXPECT_TRUE(result.has_value()) << result.error().Message();
        WaitForActivation(RunTargetActivationSource::kStateManagerRequest, "Startup");
        const auto stop_duration = std::chrono::steady_clock::now() - start;

        EXPECT_LT(stop_duration, kMaxStopDuration)
            << "Stopping the daemon took "
            << std::chrono::duration_cast<std::chrono::milliseconds>(stop_duration).count()
            << " ms, it was probably stopped forcefully";

        // The activation completes once the Launch Manager observed the termination of the daemon. It must have
        // reaped the daemon by then.
        EXPECT_TRUE(wait_until_process_gone(daemon_pid, std::chrono::seconds(2))) << "The stopped daemon still exists";
    }

    TEST_STEP("Activate the Run Target with the daemon again")
    {
        const auto result = client->activate_run_target("rt_daemon", ActivationType::Forced);
        EXPECT_TRUE(result.has_value()) << result.error().Message();
        WaitForActivation(RunTargetActivationSource::kStateManagerRequest, "rt_daemon");

        daemon_pid = wait_for_daemon_pid();
        ASSERT_GT(daemon_pid, 0) << "Could not read the pid of the restarted daemon";
    }

    TEST_STEP("Killing the daemon starts its recovery")
    {
        ASSERT_EQ(kill(daemon_pid, SIGKILL), 0) << "Failed to kill the daemon";
        WaitForActivation(RunTargetActivationSource::kRecoveryAction, "fallback_run_target");
        EXPECT_TRUE(std::filesystem::exists(fallback_file)) << "The fallback Run Target was not activated";
        EXPECT_TRUE(wait_until_process_gone(daemon_pid, std::chrono::seconds(2))) << "The killed daemon was not reaped";
    }

    TEST_STEP("The termination is handled only once")
    {
        expect_no_events(std::chrono::seconds(2));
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
