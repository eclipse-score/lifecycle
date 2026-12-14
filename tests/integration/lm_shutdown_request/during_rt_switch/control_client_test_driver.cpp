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

// A shutdown request takes priority over a Run Target activation in progress, as SIGTERM
// does. The control client starts the activation of gated_run_target and requests the
// shutdown while that activation is in progress: gated_component is never released, so
// it never reports running. The launch manager must cancel the activation instead of
// waiting for the ready timeout of gated_component: it stops gated_component while it is
// still starting, then stops this control client and exits.
using LmShutdownRequestDuringRtSwitch = ActivationFixture;

namespace
{
constexpr std::string_view kGatedComponent = "gated_component";
}  // namespace

TEST_F(LmShutdownRequestDuringRtSwitch, ControlClient)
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

    TEST_STEP("Start the activation of gated_run_target")
    {
        BlockRunTargetActivation(*client, "gated_run_target", kGatedComponent);
    }

    TEST_STEP("Request shutdown while the activation is in progress")
    {
        const auto result = client->lm_shutdown();
        ASSERT_TRUE(result.has_value()) << result.error().Message();
    }

    // The launch manager stops this process as part of the shutdown.
    TestRunner::WaitForTermination();

    TEST_STEP("Verify gated_component was stopped while it was starting")
    {
        // gated_component is never released, so it writes its exiting file only when the
        // launch manager stops it while it is still starting. It depends on this control
        // client, so the launch manager must stop it before it stops this process.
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
