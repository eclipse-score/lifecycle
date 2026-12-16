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
#include <chrono>
#include <cstdlib>
#include <future>
#include <memory>
#include <thread>

#include "tests/integration/lm_fast_shutdown/common.hpp"
#include "tests/utils/fixtures/activation.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>

using namespace score::mw::lifecycle;
using namespace lm_fast_shutdown;

// After a fast shutdown, the processes started by the launch manager keep running and can
// still call their client libraries: the calls return, with an error where the launch manager
// is needed, instead of crashing or blocking. The survivor checks this as well.
using LmFastShutdownChildrenSurvive = ActivationFixture;

TEST_F(LmFastShutdownChildrenSurvive, ControlClient)
{
    std::unique_ptr<ILmControl> client;
    const pid_t launch_manager = getppid();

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

    TEST_STEP("Request fast shutdown")
    {
        const auto result = client->lm_fast_shutdown();
        ASSERT_TRUE(result.has_value()) << result.error().Message();
    }

    TEST_STEP("Launch manager exits without stopping this process")
    {
        ASSERT_TRUE(waitUntilLaunchManagerExited(launch_manager, std::chrono::seconds{5}))
            << "The launch manager did not exit";
        EXPECT_FALSE(TestRunner::g_exit_requested.load()) << "The launch manager sent SIGTERM to this process";
    }

    TEST_STEP("The client libraries can still be called")
    {
        std::promise<bool> calls_returned;
        auto calls = calls_returned.get_future();
        // Detached, so that a blocking call fails the test instead of hanging it, as the destructor of a future from
        // std::async would wait for the call.
        std::thread{[client = std::move(client), returned = std::move(calls_returned)]() mutable {
            const auto active_run_target = client->get_active_run_target();
            const auto shutdown = client->lm_shutdown();
            report_running();
            client.reset();
            returned.set_value(!active_run_target.has_value() && !shutdown.has_value());
        }}.detach();
        ASSERT_EQ(calls.wait_for(std::chrono::seconds{5}), std::future_status::ready) << "A client library call blocks";
        EXPECT_TRUE(calls.get()) << "A call that needs the launch manager succeeded";
    }
}

int main()
{
    ignoreSigpipe();
    TestRunner::Init();
    if (!writePidFile(kControlClient))
    {
        return EXIT_FAILURE;
    }
    const auto result = TestRunner::RunTests();
    // The launch manager has exited, so this process is not stopped by it: the test waits for this file instead.
    static_cast<void>(touch_file(kControlClientDone));
    return result;
}
