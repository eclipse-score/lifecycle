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
#include <fstream>

#include "tests/utils/fixtures/activation.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>

using namespace score::mw::lifecycle;

using DelayReadyCondition = ActivationFixture;

/// @brief File storing the time at which the activation of the Run Target "delay" was requested.
constexpr std::string_view kActivationRequestedFile = "activation_requested";

TEST_F(DelayReadyCondition, ControlClientTestDriver)
{
    ASSERT_TRUE(check_clean({fallback_file, test_failed_file, kActivationRequestedFile}));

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

    TEST_STEP("Store the time of the activation request")
    {
        // The delayed component is started after this time, so its dependent must start at least the delay later.
        const auto now = std::chrono::steady_clock::now().time_since_epoch();
        std::ofstream file{std::string{kActivationRequestedFile}};
        file << std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
        ASSERT_TRUE(file.good());
    }

    TEST_STEP("Activate Run Target with the delayed component")
    {
        const auto result = client->activate_run_target("delay", ActivationType::Forced);
        EXPECT_TRUE(result.has_value()) << result.error().Message();
    }

    TEST_STEP("Callback for Run Target delay")
    {
        WaitForActivation(RunTargetActivationSource::kStateManagerRequest, "delay");
    }

    TEST_STEP("Activate Run Target with the component terminating during the delay")
    {
        const auto result = client->activate_run_target("terminating", ActivationType::Forced);
        EXPECT_TRUE(result.has_value()) << result.error().Message();
    }

    TEST_STEP("Callback for Run Target fallback")
    {
        WaitForActivation(RunTargetActivationSource::kRecoveryAction, "fallback_run_target");
    }

    TEST_STEP("Dependent of the terminated component was not started")
    {
        EXPECT_FALSE(std::filesystem::exists(test_failed_file));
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
