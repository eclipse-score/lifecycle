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
//   - A Run Target "rt_self_terminating_exit" additionally containing the self-terminating
//     "self_terminating_daemon_exit", which calls procmgr_daemon(EXIT_SUCCESS, ...) and exits with EXIT_FAILURE once
//     daemon_crash_trigger_file exists
//   - A Run Target "rt_self_terminating_abort" additionally containing the self-terminating
//     "self_terminating_daemon_abort", which calls procmgr_daemon(EXIT_SUCCESS, ...) and crashes with std::abort()
//     once daemon_crash_trigger_file exists
//   - A fallback Run Target that touches the fallback file
//
// A self-terminating component terminating with status 0 is expected, any other status starts its recovery. For a
// daemon that exits, the Launch Manager observes the status passed to procmgr_daemon(), for a daemon killed by a
// signal it observes the signal.

using namespace score::mw::lifecycle;

using DaemonExitStatus = ActivationFixture;

namespace
{
/// @brief Upper bound for the Launch Manager to detect the crash and complete the recovery. Generous for QEMU.
constexpr std::chrono::seconds kRecoveryTimeout{5};

/// @brief Time in which no unexpected activation must happen.
constexpr std::chrono::seconds kQuietPeriod{2};

/// @brief Upper bound for the Launch Manager to reap a terminated daemon.
constexpr std::chrono::seconds kReapTimeout{2};

/// @brief Activates @p run_target, waits until the daemon of it has written its pid file and checks that the daemon
/// is tracked, i.e. that procmgr_daemon() did not start a recovery.
/// @return The pid of the daemon, or -1 on failure.
pid_t activateDaemon(ILmControl& client, const RunTargetName& run_target)
{
    const auto result = client.activate_run_target(run_target, ActivationType::Forced);
    EXPECT_TRUE(result.has_value()) << result.error().Message();
    wait_for_activation([&run_target](RunTargetActivationSource source, RunTargetName target) {
        EXPECT_EQ(source, RunTargetActivationSource::kStateManagerRequest);
        EXPECT_EQ(target, run_target);
    });

    EXPECT_TRUE(wait_for_file(daemon_pid_file));
    const pid_t pid = read_pid_file(daemon_pid_file);
    EXPECT_GT(pid, 0) << "Could not read the pid of the daemon";

    expect_no_events(kQuietPeriod);
    EXPECT_TRUE((pid > 0) && process_exists(pid)) << "The daemon is not running anymore";
    EXPECT_FALSE(std::filesystem::exists(fallback_file)) << "The fallback Run Target was activated";
    return pid;
}
}  // namespace

TEST_F(DaemonExitStatus, ControlClientTestDriver)
{
    ASSERT_TRUE(check_clean({fallback_file, daemon_pid_file, daemon_crash_trigger_file}));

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

    TEST_STEP("Activate the Run Target with the self-terminating daemon that exits")
    {
        daemon_pid = activateDaemon(*client, "rt_self_terminating_exit");
        ASSERT_GT(daemon_pid, 0);
    }

    TEST_STEP("The daemon exiting with EXIT_FAILURE is an expected termination")
    {
        // The Launch Manager observes the status passed to procmgr_daemon() (EXIT_SUCCESS), so the termination of
        // the self-terminating daemon is expected and no recovery is started.
        ASSERT_TRUE(touch_file(daemon_crash_trigger_file));
        EXPECT_TRUE(wait_until_process_gone(daemon_pid, kReapTimeout)) << "The exited daemon was not reaped";
        expect_no_events(kQuietPeriod);
        EXPECT_FALSE(std::filesystem::exists(fallback_file)) << "The fallback Run Target was activated";
    }

    TEST_STEP("Activate the Run Target with the self-terminating daemon that crashes")
    {
        // Remove the files of the previous daemon, so the next one neither crashes right away nor is mistaken for it.
        ASSERT_TRUE(check_clean({daemon_crash_trigger_file, daemon_pid_file}, false));
        daemon_pid = activateDaemon(*client, "rt_self_terminating_abort");
        ASSERT_GT(daemon_pid, 0);
    }

    TEST_STEP("The daemon crashing with SIGABRT starts its recovery")
    {
        // The Launch Manager observes the signal, so the termination is unexpected also for a self-terminating
        // component.
        ASSERT_TRUE(touch_file(daemon_crash_trigger_file));
        wait_for_activation(
            [](RunTargetActivationSource source, RunTargetName target) {
                EXPECT_EQ(source, RunTargetActivationSource::kRecoveryAction);
                EXPECT_EQ(target, "fallback_run_target");
            },
            kRecoveryTimeout);
        EXPECT_TRUE(std::filesystem::exists(fallback_file)) << "The fallback Run Target was not activated";
        EXPECT_TRUE(wait_until_process_gone(daemon_pid, kReapTimeout)) << "The crashed daemon was not reaped";
    }

    TEST_STEP("The crash is handled only once")
    {
        expect_no_events(kQuietPeriod);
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
