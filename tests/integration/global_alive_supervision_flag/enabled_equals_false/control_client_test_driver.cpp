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

#include "tests/integration/global_alive_supervision_flag/supervised_app.hpp"
#include "tests/utils/fixtures/activation.hpp"
#include "tests/utils/test_helper/process_utils.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>
#include <sys/types.h>
#include <chrono>
#include <csignal>

using namespace score::mw::lifecycle;
using namespace global_alive_supervision_flag;

// Given a correct configuration with:
//   - The global alive supervision switch launch_manager.alive_supervision.enabled set to false
//   - An initial Run Target named "Startup" containing "control_client_test_driver"
//   - A Run Target named "supervised" containing "control_client_test_driver" and "supervised_component", which
//     configures alive supervision
//   - A fallback Run Target containing "control_client_test_driver"
//
// Verifies that "supervised_component" is not alive supervised: it starts although its Alive instance gets no alive
// interface, and when it stops reporting alive notifications, the Launch Manager keeps it running and does not
// activate the fallback Run Target.

namespace
{
/// @brief Time to wait for an unexpected recovery. The configured supervision would fail after
/// (failed_cycles_tolerance + 1) * reporting_cycle_ms = 200 ms, plus one evaluation cycle of 50 ms.
constexpr std::chrono::milliseconds kNoRecoveryTimeout{2000};
}  // namespace

using GlobalAliveSupervisionFlagDisabled = ActivationFixture;

TEST_F(GlobalAliveSupervisionFlagDisabled, ControlClientTestDriver)
{
    ASSERT_TRUE(check_clean({kPidFile}));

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

    TEST_STEP("Activate Run Target supervised")
    {
        const auto result = client->activate_run_target("supervised", ActivationType::Forced);
        ASSERT_TRUE(result.has_value()) << result.error().Message();
    }

    TEST_STEP("Callback for Run Target supervised")
    {
        WaitForActivation(RunTargetActivationSource::kStateManagerRequest, "supervised");
    }

    pid_t pid{-1};
    TEST_STEP("Read pid of supervised process")
    {
        pid = read_supervised_app_pid();
        ASSERT_GT(pid, 0) << "Could not read pid from " << kPidFile;
    }

    TEST_STEP("Stop alive notifications")
    {
        // The supervised process stops reporting alive notifications when it receives SIGUSR1.
        ASSERT_EQ(kill(pid, SIGUSR1), 0);
    }

    TEST_STEP("Verify no recovery is triggered")
    {
        expect_no_events(kNoRecoveryTimeout);
    }

    TEST_STEP("Verify supervised process is still running")
    {
        EXPECT_TRUE(test_helper::process_is_running(kSupervisedAppName)) << "Supervised process was stopped";
        EXPECT_EQ(read_supervised_app_pid(), pid) << "Supervised process was restarted";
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
