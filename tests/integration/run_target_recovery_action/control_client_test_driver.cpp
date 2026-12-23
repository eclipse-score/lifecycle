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
#include "tests/utils/test_helper/crash_process.hpp"
#include "tests/utils/test_helper/gated_process.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>
#include <chrono>
#include <fstream>
#include <memory>
#include <string>
#include <string_view>
#include <thread>

using namespace score::mw::lifecycle;

// Given a correct configuration with:
//   - An initial Run Target "Startup" containing "control_client_test_driver"
//   - A Run Target "rt_switch_action" containing "crashing_switch_action", whose component recovery action
//     is "switch to fallback_run_target", i.e. not a component-level restart
//   - A Run Target "rt_unconfigured" containing "crashing_unconfigured", which has no component recovery action
//     configured at all
//   - A Run Target "rt_restart_exhausted" containing "crashing_restart_fails", whose restart recovery action fails
//   - Both of these Run Targets have the Run Target recovery action "switch to rt_recovery"
//   - A Run Target "rt_gated_switch" containing "crashing_during_switch" (restart recovery action) and "gated", which
//     keeps the transition in progress. Its Run Target recovery action is also "switch to rt_recovery"
//   - A Run Target "rt_activation_timeout" with a transition_timeout_ms of 1000 ms, containing "gated_timeout", which
//     never reports running. Its Run Target recovery action is also "switch to rt_recovery"
//   - A Run Target "rt_failing_recovery" containing "crashing_failing_recovery". Its Run Target recovery action
//     switches to "rt_broken_recovery", which contains "missing_binary", whose activation always fails. The Run Target
//     recovery action of "rt_broken_recovery" is "switch to rt_recovery"
//   - A Run Target "rt_restart_succeeds" containing "crashing_restart_succeeds", whose restart recovery action succeeds
//   - A Run Target "rt_within_timeout" with a transition_timeout_ms of 5000 ms, containing "gated_ok", which reports
//     running once released
//   - The Run Target "rt_recovery" and a fallback Run Target which both only contain the driver
//
// Verifies (comp_req__launch_man__ra_comp_failed_esc) that the Run Target recovery action is performed, instead of
// activating the fallback Run Target, if a component recovery action
//   1. is not configured (rt_unconfigured: no recovery_action in the configuration; rt_switch_action: only a
//      switch to the fallback Run Target, which is not a component recovery), or
//   2. has failed.
// Verifies (comp_req__launch_man__ra_comp_failure_switch) that the Run Target recovery action is performed if a
// component fails during a Run Target transition, even though the component has a recovery action.
// Negative cases: no Run Target recovery action is performed if the component recovery action succeeds, if a
// Run Target activation completes within its transition_timeout_ms, or if a Run Target recovery succeeds.
// Verifies (comp_req__launch_man__ra_rt_failed_esc) that the fallback Run Target is activated, and not the Run Target
// recovery action of the failed recovery transition, if the transition of a Run Target recovery action fails.
// Verifies (comp_req__launch_man__rt_activate_tout) that a Run Target activation exceeding its
// transition_timeout_ms is considered failed and triggers the Run Target recovery action. The ready_timeout_ms of the
// component is much longer than the transition timeout, so only the latter can cause the recovery.

namespace
{
constexpr std::string_view kSwitchAction = "crashing_switch_action";
constexpr std::string_view kUnconfigured = "crashing_unconfigured";
constexpr std::string_view kRestartFails = "crashing_restart_fails";
constexpr std::string_view kDuringSwitch = "crashing_during_switch";
constexpr std::string_view kGated = "gated";
constexpr std::string_view kFailingRecovery = "crashing_failing_recovery";
constexpr std::string_view kGatedTimeout = "gated_timeout";
constexpr std::string_view kRestartSucceeds = "crashing_restart_succeeds";
constexpr std::string_view kGatedOk = "gated_ok";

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

class RunTargetRecoveryAction : public ActivationFixture
{
  protected:
    /// @brief Forces the activation of @p run_target and waits until the State Manager is notified of it.
    void ActivateRunTargetAndWait(score::mw::lifecycle::ILmControl& client, const RunTargetName& run_target) const
    {
        const auto result = client.activate_run_target(run_target, ActivationType::Forced);
        ASSERT_TRUE(result.has_value()) << result.error().Message();
        WaitForActivation(RunTargetActivationSource::kStateManagerRequest, run_target);
    }
};

TEST_F(RunTargetRecoveryAction, ControlClientTestDriver)
{
    ASSERT_TRUE(check_clean(
        {startCountPath(kSwitchAction),
         pidPath(kSwitchAction),
         startCountPath(kUnconfigured),
         pidPath(kUnconfigured),
         startCountPath(kRestartFails),
         pidPath(kRestartFails),
         startCountPath(kFailingRecovery),
         pidPath(kFailingRecovery),
         startCountPath(kDuringSwitch),
         pidPath(kDuringSwitch),
         startCountPath(kRestartSucceeds),
         pidPath(kRestartSucceeds),
         restartedPath(kRestartSucceeds)}));
    for (const auto gated : {kGated, kGatedTimeout, kGatedOk})
    {
        ASSERT_TRUE(CleanAllGatedProcessFiles(gated));
    }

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

    const auto verify_recovery_run_target_active = [this, &client]() {
        WaitForActivation(RunTargetActivationSource::kRecoveryAction, "rt_recovery");
        const auto result = client->get_active_run_target();
        ASSERT_TRUE(result.has_value()) << result.error().Message();
        EXPECT_EQ(result.value(), "rt_recovery");
    };

    const auto verify_stays_active = [&client](const std::string_view run_target) {
        constexpr auto kObservation = std::chrono::milliseconds(500);
        const auto deadline = std::chrono::steady_clock::now() + kObservation;
        while (std::chrono::steady_clock::now() < deadline)
        {
            const auto result = client->get_active_run_target();
            ASSERT_TRUE(result.has_value()) << result.error().Message();
            ASSERT_EQ(result.value(), run_target);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    };

    TEST_STEP("Component without recovery action crashes")
    {
        ASSERT_NO_FATAL_FAILURE(ActivateRunTargetAndWait(*client, "rt_switch_action"));
        ASSERT_TRUE(CrashInComponent(pidPath(kSwitchAction)));
    }

    TEST_STEP("Run Target recovery action activates rt_recovery instead of the fallback")
    {
        verify_recovery_run_target_active();
        EXPECT_EQ(read_value(startCountPath(kSwitchAction)), 1) << "The component must not be restarted";
    }

    // Negative case of comp_req__launch_man__ra_rt_failed_esc: a successful Run Target recovery is not escalated.
    TEST_STEP("The successful Run Target recovery is not escalated to the fallback Run Target")
    {
        ASSERT_NO_FATAL_FAILURE(verify_stays_active("rt_recovery"));
    }

    TEST_STEP("Component without any configured recovery action crashes")
    {
        ASSERT_NO_FATAL_FAILURE(ActivateRunTargetAndWait(*client, "rt_unconfigured"));
        ASSERT_TRUE(CrashInComponent(pidPath(kUnconfigured)));
    }

    TEST_STEP("Run Target recovery action activates rt_recovery for the unconfigured component")
    {
        verify_recovery_run_target_active();
        EXPECT_EQ(read_value(startCountPath(kUnconfigured)), 1) << "The component must not be restarted";
        ASSERT_NO_FATAL_FAILURE(verify_stays_active("rt_recovery"));
    }

    TEST_STEP("Component whose restart recovery action fails crashes")
    {
        ASSERT_NO_FATAL_FAILURE(ActivateRunTargetAndWait(*client, "rt_restart_exhausted"));
        ASSERT_TRUE(CrashInComponent(pidPath(kRestartFails)));
    }

    TEST_STEP("Run Target recovery action activates rt_recovery after the failed component recovery")
    {
        verify_recovery_run_target_active();
        // The initial start and the single, failed, restart attempt.
        EXPECT_EQ(read_value(startCountPath(kRestartFails)), 2);
    }

    TEST_STEP("Start a transition that is kept in progress by the gated component")
    {
        ASSERT_NO_FATAL_FAILURE(BlockRunTargetActivation(*client, "rt_gated_switch", kGated));
    }

    TEST_STEP("Component with a restart recovery action crashes during the transition")
    {
        ASSERT_TRUE(CrashInComponent(pidPath(kDuringSwitch)));
    }

    TEST_STEP("Run Target recovery action activates rt_recovery")
    {
        verify_recovery_run_target_active();
        ASSERT_NO_FATAL_FAILURE(WaitForGatedProcessExit(kGated));
        EXPECT_EQ(read_value(startCountPath(kDuringSwitch)), 1)
            << "The component recovery action must not be executed during a transition";
    }

    TEST_STEP("Start a transition that never completes")
    {
        ASSERT_NO_FATAL_FAILURE(BlockRunTargetActivation(*client, "rt_activation_timeout", kGatedTimeout));
    }

    TEST_STEP("Run Target recovery action activates rt_recovery after the transition timeout")
    {
        verify_recovery_run_target_active();
        ASSERT_NO_FATAL_FAILURE(WaitForGatedProcessExit(kGatedTimeout));
    }

    // Negative case of comp_req__launch_man__rt_activate_tout
    TEST_STEP("Run Target activation which completes within its transition timeout")
    {
        ASSERT_NO_FATAL_FAILURE(BlockRunTargetActivation(*client, "rt_within_timeout", kGatedOk));
        UnblockRunTargetActivation(kGatedOk);
        WaitForActivation(RunTargetActivationSource::kStateManagerRequest, "rt_within_timeout");
    }

    TEST_STEP("No Run Target recovery action is performed for the completed activation")
    {
        ASSERT_NO_FATAL_FAILURE(verify_stays_active("rt_within_timeout"));
    }

    // Negative case of comp_req__launch_man__ra_comp_failed_esc and comp_req__launch_man__ra_comp_failure_switch
    TEST_STEP("Component with a successful restart recovery action crashes outside of a transition")
    {
        ASSERT_NO_FATAL_FAILURE(ActivateRunTargetAndWait(*client, "rt_restart_succeeds"));
        ASSERT_TRUE(CrashInComponent(pidPath(kRestartSucceeds)));
        ASSERT_TRUE(wait_for_file(restartedPath(kRestartSucceeds), std::chrono::seconds(10)));
    }

    TEST_STEP("Only the component is restarted and no Run Target recovery action is performed")
    {
        EXPECT_EQ(read_value(startCountPath(kRestartSucceeds)), 2);
        ASSERT_NO_FATAL_FAILURE(verify_stays_active("rt_restart_succeeds"));
    }

    TEST_STEP("Component crashes, and the Run Target recovery transition to rt_broken_recovery fails")
    {
        ASSERT_NO_FATAL_FAILURE(ActivateRunTargetAndWait(*client, "rt_failing_recovery"));
        ASSERT_TRUE(CrashInComponent(pidPath(kFailingRecovery)));
    }

    TEST_STEP("Fallback Run Target is activated, not the recovery action of rt_broken_recovery")
    {
        WaitForActivation(RunTargetActivationSource::kRecoveryAction, "fallback_run_target");
        const auto result = client->get_active_run_target();
        ASSERT_TRUE(result.has_value()) << result.error().Message();
        EXPECT_EQ(result.value(), "fallback_run_target");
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
