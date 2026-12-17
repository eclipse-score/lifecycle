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
#include <memory>

#include "tests/utils/fixtures/activation.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>

using namespace score::mw::lifecycle;

// Once a shutdown was requested with lm_shutdown(), a repeated request and a SIGTERM
// have no further effect: the launch manager accepts the repeated request, continues
// the shutdown and exits.
using LmShutdownRequestRepeated = ActivationFixture;

TEST_F(LmShutdownRequestRepeated, ControlClient)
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

    TEST_STEP("Request shutdown")
    {
        const auto result = client->lm_shutdown();
        ASSERT_TRUE(result.has_value()) << result.error().Message();
    }

    TEST_STEP("Request shutdown again")
    {
        const auto result = client->lm_shutdown();
        EXPECT_TRUE(result.has_value()) << result.error().Message();
    }

    TEST_STEP("Send SIGTERM to the launch manager")
    {
        TestRunner::EndTest();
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
