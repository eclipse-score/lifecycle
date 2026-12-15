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

#include "tests/utils/fixtures/activation.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>

// Given a correct configuration with:
//   - An initial Run Target named "Startup" with component_logging and component_deactivated_by_switch
//   - A Run Target named "switch_target" with component_logging and component_activated_by_switch

using namespace score::mw::lifecycle;

using ComponentActivationLog = ActivationFixture;

TEST_F(ComponentActivationLog, ControlClientTestDriver)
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

    TEST_STEP("Wait for Run Target Startup")
    {
        WaitForActivation(RunTargetActivationSource::kInitialActivation, "Startup");
    }

    // When switching to switch_target, component_deactivated_by_switch is stopped and
    // component_activated_by_switch is started.
    TEST_STEP("Activate Run Target switch_target")
    {
        const auto result = client->activate_run_target("switch_target", ActivationType::Forced);
        ASSERT_TRUE(result.has_value()) << result.error().Message();
    }

    TEST_STEP("Wait for Run Target switch_target")
    {
        WaitForActivation(RunTargetActivationSource::kStateManagerRequest, "switch_target");
    }
    // component_activated_by_switch is stopped when the launch manager shuts down.
}

int main()
{
    TestRunner::Init();
    const auto result = TestRunner::RunTests();
    TestRunner::EndTest();
    TestRunner::WaitForTermination();
    return result;
}
