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

#include "tests/integration/clean_exit_allowed_flag/exiting_components.hpp"
#include "tests/utils/fixtures/activation.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>
#include <chrono>
#include <string>

using namespace score::mw::lifecycle;
using namespace clean_exit_allowed_flag;

// Given a correct configuration with:
//   - An initial Run Target named "Startup" containing "control_client_test_driver"
//   - For each ready condition that supports clean_exit_allowed (process_started, running_reported, file_state and
//     delay), a component running exiting_process with this ready condition and clean_exit_allowed set to true, and
//     a Run Target containing "control_client_test_driver" and this component
//   - A fallback Run Target containing "control_client_test_driver"
//
// Verifies for each of these ready conditions: when the process of the component exits with status 0 after the
// component became ready, the Launch Manager does not treat this as a failure and does not activate the fallback
// Run Target.

namespace
{
/// @brief Time to wait for an unexpected recovery after the clean exit.
constexpr std::chrono::milliseconds kNoRecoveryTimeout{1000};
}  // namespace

using CleanExitAllowed = ActivationFixture;

TEST_F(CleanExitAllowed, ControlClientTestDriver)
{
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

    for (const ExitingComponent& exiting : kExitingComponents)
    {
        const std::string component{exiting.component};
        const std::string run_target{exiting.run_target};
        const RunTargetName run_target_name{run_target};
        ASSERT_TRUE(check_clean({exitTriggerPath(component), exitingPath(component)}));

        TEST_STEP("Activate Run Target " + run_target)
        {
            const auto result = client->activate_run_target(run_target_name, ActivationType::Forced);
            ASSERT_TRUE(result.has_value()) << result.error().Message();
        }

        TEST_STEP("Callback for Run Target " + run_target)
        {
            WaitForActivation(RunTargetActivationSource::kStateManagerRequest, run_target_name);
        }

        TEST_STEP("Let " + component + " exit with status 0")
        {
            ASSERT_TRUE(touch_file(exitTriggerPath(component)));
            ASSERT_TRUE(wait_for_file(exitingPath(component)));
        }

        TEST_STEP("Verify no recovery is triggered after the clean exit of " + component)
        {
            expect_no_events(kNoRecoveryTimeout);
        }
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
