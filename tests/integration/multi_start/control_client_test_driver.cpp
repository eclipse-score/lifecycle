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
#include <memory>
#include <string>

#include "tests/utils/fixtures/activation.hpp"
#include "tests/utils/test_helper/gated_process.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>

using namespace score::mw::lifecycle;

namespace
{
/// The PROCESSIDENTIFIER of the three components that use the same executable (gated_process).
const std::string kInstance1{"instance_1"};
const std::string kInstance2{"instance_2"};
const std::string kInstance3{"instance_3"};
}  // namespace

TEST_F(ActivationFixture, GivenThreeComponentsWithTheSameExecutable_WhenTheirRunTargetIsActivated_ThenAllInstancesRun)
{
    std::unique_ptr<ILmControl> client;

    for (const auto& instance : {kInstance1, kInstance2, kInstance3})
    {
        ASSERT_TRUE(check_clean({gatedStartedPath(instance), gatedReleasePath(instance), gatedExitingPath(instance)}));
    }

    TEST_STEP("Initialize client")
    {
        auto maybe_client = InitializeClient();
        ASSERT_TRUE(maybe_client.has_value());
        client = std::move(maybe_client).value();
    }

    TEST_STEP("Report running")
    {
        report_running();
    }

    TEST_STEP("Wait for the initial run target to start")
    {
        WaitForActivation(RunTargetActivationSource::kInitialActivation, "Startup");
    }

    TEST_STEP("Activate Run Target MultiStart")
    {
        const auto result = client->activate_run_target("MultiStart", ActivationType::Forced);
        ASSERT_TRUE(result.has_value()) << result.error().Message();
    }

    // Each instance creates its own started file and then waits for its release file. The started files of all
    // three instances therefore show that three separate processes of the executable run at the same time,
    // independent of whether the Launch Manager considers the Run Target activated.
    TEST_STEP("Wait until all instances started")
    {
        ASSERT_TRUE(
            wait_for_files({gatedStartedPath(kInstance1), gatedStartedPath(kInstance2), gatedStartedPath(kInstance3)}));
    }

    TEST_STEP("Release all instances")
    {
        for (const auto& instance : {kInstance1, kInstance2, kInstance3})
        {
            ASSERT_TRUE(touch_file(gatedReleasePath(instance)));
        }
    }

    TEST_STEP("Callback for Run Target MultiStart")
    {
        WaitForActivation(RunTargetActivationSource::kStateManagerRequest, "MultiStart");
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
