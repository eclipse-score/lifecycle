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
#include "common.hpp"
#include <gtest/gtest.h>

#include "tests/utils/fixtures/activation.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>

#include <chrono>

// The State Manager of this test. The Launch Manager offers its control service right before it starts this
// process, while it starts the concurrent fd_check components in parallel. After this process has switched to
// Running, the late fd_check component starts. All of them record the fds they inherited.

using namespace score::mw::lifecycle;

using FdInheritance = ActivationFixture;

TEST_F(FdInheritance, ControlClientTestDriver)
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

    TEST_STEP("Activate Run Target Running")
    {
        const auto result = client->activate_run_target("Running", ActivationType::Forced);
        ASSERT_TRUE(result.has_value()) << result.error().Message();
    }

    TEST_STEP("Callback for Run Target Running")
    {
        WaitForActivation(RunTargetActivationSource::kStateManagerRequest, "Running");
    }

    TEST_STEP("Wait for the results of all fd_check components")
    {
        const auto timeout = std::chrono::seconds(10);
        for (const auto result : concurrent_results)
        {
            EXPECT_TRUE(wait_for_file(result, timeout));
        }
        EXPECT_TRUE(wait_for_file(late_result, timeout));
    }
}

int main()
{
    TestRunner::Init();
    const auto result = TestRunner::RunTests();
    TestRunner::EndTest();
    return result;
}
