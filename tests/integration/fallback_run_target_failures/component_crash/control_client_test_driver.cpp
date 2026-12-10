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

#include <unistd.h>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <fstream>
#include <memory>
#include <string>
#include <thread>

#include "tests/integration/fallback_run_target_failures/component_crash/crash_files.hpp"
#include "tests/utils/fixtures/activation.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>

using namespace score::mw::lifecycle;

using FallbackComponentCrash = ActivationFixture;

namespace
{
/// @return The pid stored in `path`, or -1 if it could not be read.
long read_pid(const std::string& path)
{
    std::ifstream file{path};
    long pid = -1;
    if (!(file >> pid))
    {
        return -1;
    }
    return pid;
}

/// @return True if the process `original_ppid` (our original parent) has terminated.
bool parent_terminated(const pid_t original_ppid)
{
    // Linux reparents orphans, so getppid() changes. On QNX getppid() keeps returning the dead
    // parent's pid, so additionally check whether that pid still exists.
    return (getppid() != original_ppid) || ((kill(original_ppid, 0) == -1) && (errno == ESRCH));
}

/// @return True if the Launch Manager (our parent, `original_ppid`) terminated within `timeout`.
bool wait_for_parent_death(const pid_t original_ppid, const std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!parent_terminated(original_ppid))
    {
        if (std::chrono::steady_clock::now() >= deadline)
        {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return true;
}
}  // namespace

TEST_F(FallbackComponentCrash, ControlClientTestDriver)
{
    // The Launch Manager is our parent; remember it so we can detect when it aborts.
    const pid_t lm_pid = getppid();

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

    TEST_STEP("Request the fallback Run Target explicitly")
    {
        const auto result = client->activate_run_target("fallback_run_target", ActivationType::Forced);
        EXPECT_TRUE(result.has_value()) << result.error().Message();
    }

    TEST_STEP("Wait until the fallback Run Target is active")
    {
        // The activation callback fires when the fallback transition completes, so the fallback is the
        // active Run Target once this returns.
        WaitForActivation(RunTargetActivationSource::kStateManagerRequest, "fallback_run_target");
    }

    TEST_STEP("Crash a component of the active fallback Run Target")
    {
        const long pid = read_pid(std::string{crashing_component_pid_file});
        ASSERT_GT(pid, 0) << "Could not read the crashing component's pid";
        ASSERT_EQ(kill(static_cast<pid_t>(pid), SIGKILL), 0) << "Failed to kill the crashing component";
    }

    TEST_STEP("Expect the Launch Manager to abort (watchdog reset)")
    {
        // The crash of a component of the active fallback Run Target is unrecoverable, so the Launch
        // Manager reports a critical error and aborts. We observe that as our parent terminating.
        EXPECT_TRUE(wait_for_parent_death(lm_pid, std::chrono::seconds(10)))
            << "The Launch Manager did not abort after the fallback component crashed";
    }
}

int main()
{
    TestRunner::Init();
    const auto result = TestRunner::RunTests();
    // Do not EndTest()/WaitForTermination(): the Launch Manager has aborted (verified above), so there
    // is no parent to signal and nothing to wait for.
    return result;
}
