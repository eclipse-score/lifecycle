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
#include <memory>

#include "tests/integration/lm_fast_shutdown/common.hpp"
#include "tests/utils/fixtures/activation.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>

using namespace score::mw::lifecycle;
using namespace lm_fast_shutdown;

// After a fast shutdown request, the launch manager processes no further requests: a second
// lm_fast_shutdown() and a lm_shutdown() fail. The fast shutdown itself is not affected: the
// launch manager exits without stopping any process.
using LmFastShutdownRepeated = ActivationFixture;

TEST_F(LmFastShutdownRepeated, ControlClient)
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

    TEST_STEP("Further shutdown requests fail")
    {
        // Rejected with kShuttingDown while the launch manager still serves requests, or kCommunicationError
        // once it has exited.
        EXPECT_FALSE(client->lm_fast_shutdown().has_value()) << "A second fast shutdown request was accepted";
        EXPECT_FALSE(client->lm_shutdown().has_value()) << "A regular shutdown request was accepted";
    }

    TEST_STEP("Launch manager exits without stopping this process")
    {
        ASSERT_TRUE(waitUntilLaunchManagerExited(launch_manager, std::chrono::seconds{5}))
            << "The launch manager did not exit";
        EXPECT_FALSE(TestRunner::g_exit_requested.load()) << "The launch manager sent SIGTERM to this process";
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
