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

#include "tests/integration/component_restart/component_restart_files.hpp"
#include "tests/utils/fixtures/activation.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>
#include <sys/types.h>
#include <csignal>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>

using namespace score::mw::lifecycle;

// Given a correct configuration with:
//   - An initial Run Target "Startup" containing "control_client_test_driver"
//   - A Run Target "rt_no_component_action" containing "crashing_no_action", which has no component recovery action
//   - A Run Target "rt_restart_exhausted" containing "crashing_restart_fails", whose restart recovery action fails
//   - Both of these Run Targets have the Run Target recovery action "switch to rt_recovery"
//   - The Run Target "rt_recovery" and a fallback Run Target which both only contain the driver
//
// Verifies (comp_req__launch_man__ra_comp_failed_esc) that the Run Target recovery action is performed, instead of
// activating the fallback Run Target, if a component recovery action
//   1. is not configured, or
//   2. has failed.

namespace
{
constexpr std::string_view kNoAction = "crashing_no_action";
constexpr std::string_view kRestartFails = "crashing_restart_fails";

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
}  // namespace

using RunTargetRecoveryAction = ActivationFixture;

TEST_F(RunTargetRecoveryAction, ControlClientTestDriver)
{
    ASSERT_TRUE(check_clean(
        {startCountPath(kNoAction), pidPath(kNoAction), startCountPath(kRestartFails), pidPath(kRestartFails)}));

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

    const auto crash_in_run_target = [this, &client](
                                         const RunTargetName& run_target, const std::string_view component) {
        const auto result = client->activate_run_target(run_target, ActivationType::Forced);
        ASSERT_TRUE(result.has_value()) << result.error().Message();
        WaitForActivation(RunTargetActivationSource::kStateManagerRequest, run_target);

        const auto pid = static_cast<pid_t>(read_value(pidPath(component)));
        ASSERT_GT(pid, 0) << "Could not read pid of " << component;
        ASSERT_EQ(kill(pid, SIGKILL), 0);
    };

    const auto verify_recovery_run_target_active = [this, &client]() {
        WaitForActivation(RunTargetActivationSource::kRecoveryAction, "rt_recovery");
        const auto result = client->get_active_run_target();
        ASSERT_TRUE(result.has_value()) << result.error().Message();
        EXPECT_EQ(result.value(), "rt_recovery");
    };

    TEST_STEP("Component without recovery action crashes")
    {
        crash_in_run_target("rt_no_component_action", kNoAction);
    }

    TEST_STEP("Run Target recovery action activates rt_recovery instead of the fallback")
    {
        verify_recovery_run_target_active();
        EXPECT_EQ(read_value(startCountPath(kNoAction)), 1) << "The component must not be restarted";
    }

    TEST_STEP("Component whose restart recovery action fails crashes")
    {
        crash_in_run_target("rt_restart_exhausted", kRestartFails);
    }

    TEST_STEP("Run Target recovery action activates rt_recovery after the failed component recovery")
    {
        verify_recovery_run_target_active();
        // The initial start and the single, failed, restart attempt.
        EXPECT_EQ(read_value(startCountPath(kRestartFails)), 2);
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
