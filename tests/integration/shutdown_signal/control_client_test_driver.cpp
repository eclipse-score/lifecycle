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
#include <cerrno>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <string>

#include "common.hpp"
#include "tests/utils/fixtures/activation.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>

using namespace score::mw::lifecycle;

using ShutdownSignal = ActivationFixture;

namespace
{

/// @brief Checks that the process which recorded its PID in `files.pid` is gone.
void VerifyPidGone(const ModeFiles& files, const std::string& description)
{
    pid_t pid{};
    std::ifstream pid_file{std::string{files.pid}, std::ios::binary};
    ASSERT_TRUE(pid_file.read(reinterpret_cast<char*>(&pid), sizeof(pid)))
        << "Failed to read the PID of the " << description << " from " << files.pid;

    EXPECT_EQ(kill(pid, 0), -1) << "The " << description << " (pid " << pid << ") is still alive";
    EXPECT_EQ(errno, ESRCH) << "unexpected errno probing the " << description << " (pid " << pid << ")";
}

}  // namespace

TEST_F(ShutdownSignal, Daemon)
{
    ASSERT_TRUE(check_clean({
        kGraceful.pid,
        kGraceful.sigterm_received,
        kGraceful.exited_gracefully,
        kStubborn.pid,
        kStubborn.sigterm_received,
        kStubborn.exited_gracefully,
        kImmediate.pid,
        kImmediate.sigterm_received,
        kImmediate.exited_gracefully,
    }));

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
        EXPECT_TRUE(result.has_value()) << result.error().Message();
    }

    TEST_STEP("Callback for Run Target Running")
    {
        WaitForActivation(RunTargetActivationSource::kStateManagerRequest, "Running");
    }

    // Switching away from "Running" terminates shutdown_signal_process. Because it does not
    // self-terminate on SIGTERM, the Launch Manager must escalate to SIGKILL for
    // the transition to complete.
    TEST_STEP("Activate Run Target Startup")
    {
        const auto result = client->activate_run_target("Startup", ActivationType::Forced);
        EXPECT_TRUE(result.has_value()) << result.error().Message();
    }

    TEST_STEP("Callback for Run Target Startup")
    {
        WaitForActivation(RunTargetActivationSource::kStateManagerRequest, "Startup");
    }

    TEST_STEP("Verify the graceful process was shut down by SIGTERM")
    {
        ASSERT_NO_FATAL_FAILURE(VerifyPidGone(kGraceful, "graceful process"));
        EXPECT_TRUE(std::filesystem::exists(kGraceful.sigterm_received))
            << "The graceful process did not receive a SIGTERM during shutdown";
        // No code runs after SIGKILL, so this file proves that the process was not killed.
        EXPECT_TRUE(std::filesystem::exists(kGraceful.exited_gracefully))
            << "The graceful process did not terminate by itself after the SIGTERM";
    }

    TEST_STEP("Verify the stubborn process received SIGTERM and was killed after the shutdown timeout")
    {
        ASSERT_NO_FATAL_FAILURE(VerifyPidGone(kStubborn, "stubborn process"));
        EXPECT_TRUE(std::filesystem::exists(kStubborn.sigterm_received))
            << "The stubborn process did not receive a SIGTERM during shutdown";
        EXPECT_FALSE(std::filesystem::exists(kStubborn.exited_gracefully));
    }

    TEST_STEP("Verify the process with a shutdown timeout of zero was killed without a SIGTERM")
    {
        ASSERT_NO_FATAL_FAILURE(VerifyPidGone(kImmediate, "immediate process"));

        // note this doesn't 100% prove that SIGTERM wasn't sent as it could
        // have been fast. component_UT is used for this.
        EXPECT_FALSE(std::filesystem::exists(kImmediate.sigterm_received))
            << "The process was sent a SIGTERM although its shutdown timeout is zero";
        EXPECT_FALSE(std::filesystem::exists(kImmediate.exited_gracefully));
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
