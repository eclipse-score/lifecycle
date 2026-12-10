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
//   - A Run Target "rt_crashing_daemon" additionally containing "crashing_daemon_component", which calls
//     procmgr_daemon() and crashes once daemon_crash_trigger_file exists
//   - A fallback Run Target that touches the fallback file

using namespace score::mw::lifecycle;

using DaemonCrash = ActivationFixture;

namespace
{
/// @brief Upper bound for the Launch Manager to detect the crash and complete the recovery. Generous for QEMU.
constexpr std::chrono::seconds kRecoveryTimeout{5};
}  // namespace

TEST_F(DaemonCrash, ControlClientTestDriver)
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

    TEST_STEP("Activate the Run Target with the crashing daemon")
    {
        const auto result = client->activate_run_target("rt_crashing_daemon", ActivationType::Forced);
        EXPECT_TRUE(result.has_value()) << result.error().Message();
        WaitForActivation(RunTargetActivationSource::kStateManagerRequest, "rt_crashing_daemon");
    }

    TEST_STEP("The daemon is tracked before it crashes")
    {
        // Without this check, a recovery caused by the "exited" wait record of procmgr_daemon() would make the
        // test pass for the wrong reason.
        ASSERT_TRUE(wait_for_file(daemon_pid_file));
        daemon_pid = read_pid_file(daemon_pid_file);
        ASSERT_GT(daemon_pid, 0) << "Could not read the pid of the daemon";

        expect_no_events(std::chrono::seconds(2));
        ASSERT_TRUE(process_exists(daemon_pid)) << "The daemon is not running anymore";
        ASSERT_FALSE(std::filesystem::exists(fallback_file)) << "The fallback Run Target was activated";
    }

    TEST_STEP("Make the daemon crash")
    {
        ASSERT_TRUE(touch_file(daemon_crash_trigger_file));
    }

    TEST_STEP("The crash is detected and the recovery activates the fallback Run Target")
    {
        pop_event(
            [](RunTargetActivationSource source, RunTargetName target) {
                EXPECT_EQ(source, RunTargetActivationSource::kRecoveryAction);
                EXPECT_EQ(target, "fallback_run_target");
            },
            kRecoveryTimeout);
        EXPECT_TRUE(std::filesystem::exists(fallback_file)) << "The fallback Run Target was not activated";
        EXPECT_TRUE(wait_until_process_gone(daemon_pid, std::chrono::seconds(2)))
            << "The crashed daemon was not reaped";
    }

    TEST_STEP("The crash is handled only once")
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
