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
#include <chrono>
#include <filesystem>

#include "tests/utils/fixtures/activation.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>

using namespace score::mw::lifecycle;

using ComponentActivationTimeout = ActivationFixture;

TEST_F(ComponentActivationTimeout, ReadyTimeoutFailsActivation)
{
    ASSERT_TRUE(check_clean({fallback_file}));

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

    TEST_STEP("Verify the fallback Run Target was not activated during startup")
    {
        ASSERT_FALSE(std::filesystem::exists(fallback_file))
            << "Fallback Run Target was activated before the Run Target under test was requested";
    }

    TEST_STEP("Activate Run Target run_target_slow_component")
    {
        const auto result = client->activate_run_target("run_target_slow_component", ActivationType::Forced);
        ASSERT_TRUE(result.has_value()) << result.error().Message();
    }

    // should see fallback because component times out
    wait_for_activation(
        [](RunTargetActivationSource source, RunTargetName target) {
            TEST_STEP("Callback for the fallback Run Target")
            {
                EXPECT_EQ(source, RunTargetActivationSource::kRecoveryAction)
                    << "the Run Target under test was activated instead of failing on the ready timeout";
                EXPECT_EQ(target, "fallback_run_target");
            }
        },
        std::chrono::milliseconds{3500});

    TEST_STEP("Verify the fallback Run Target was activated")
    {
        EXPECT_TRUE(std::filesystem::exists(fallback_file))
            << "the recovery action was reported but the fallback Run Target was not started";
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
