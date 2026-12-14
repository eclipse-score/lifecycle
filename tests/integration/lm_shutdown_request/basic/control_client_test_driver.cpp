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
#include <filesystem>
#include <memory>
#include <string_view>

#include "tests/utils/fixtures/activation.hpp"
#include "tests/utils/test_helper/gated_process.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>

using namespace score::mw::lifecycle;

// The control client activates gated_run_target and then requests a regular shutdown with
// lm_shutdown(). The launch manager must then shut down as on SIGTERM: it stops all
// components in dependency order, including this control client, and exits.
// gated_component depends on this control client, so it must have exited before this
// process receives SIGTERM. Nothing sends a SIGTERM to the launch manager in this test, so
// it can only exit because of the request.
using LmShutdownRequest = ActivationFixture;

namespace
{
constexpr std::string_view kGatedComponent = "gated_component";
}  // namespace

TEST_F(LmShutdownRequest, ControlClient)
{
    ASSERT_TRUE(CleanAllGatedProcessFiles(kGatedComponent));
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

    TEST_STEP("Activate gated_run_target")
    {
        // Release gated_component up front, so that it reports running as soon as it starts.
        UnblockRunTargetActivation(kGatedComponent);
        const auto result = client->activate_run_target("gated_run_target", ActivationType::Queued);
        ASSERT_TRUE(result.has_value()) << result.error().Message();
    }

    TEST_STEP("Callback for Run Target gated_run_target")
    {
        WaitForActivation(RunTargetActivationSource::kStateManagerRequest, "gated_run_target");
    }

    TEST_STEP("Request shutdown")
    {
        const auto result = client->lm_shutdown();
        ASSERT_TRUE(result.has_value()) << result.error().Message();
    }

    // The launch manager stops this process as part of the shutdown.
    TestRunner::WaitForTermination();

    TEST_STEP("Verify gated_component was stopped before the control client")
    {
        // gated_component depends on this control client. The launch manager must stop it
        // and wait until it has exited before it stops this process.
        EXPECT_TRUE(std::filesystem::exists(gatedExitingPath(kGatedComponent)))
            << "gated_component was not stopped gracefully before the control client";
    }
}

int main()
{
    TestRunner::Init();
    const auto result = TestRunner::RunTests();
    if (result != 0)
    {
        // The shutdown may not have been requested, so end the test with a SIGTERM instead.
        TestRunner::EndTest();
    }
    // The launch manager stops this process as part of the shutdown.
    TestRunner::WaitForTermination();
    return result;
}
