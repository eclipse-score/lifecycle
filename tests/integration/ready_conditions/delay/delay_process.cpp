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

/*
 * ./delay_process [--check <file> --min-delay-ms <milliseconds>] [--fail]
 *
 * Helper process for the delay ready condition test.
 * - Without arguments, it runs until it is terminated.
 * - With --check, it checks that at least --min-delay-ms have passed since the time stored in <file>,
 *   reports kRunning and then runs until it is terminated.
 * - With --fail, it exits with a failure right after start.
 */

#include <gtest/gtest.h>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <tuple>

#include "tests/utils/test_helper/arg_parser.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/report_running.h>

namespace
{
/// @brief Program argument for the file storing the reference time.
struct CheckArg
{
    static constexpr std::string_view name = "--check";
    using type = std::string_view;
    static constexpr type default_value{};
};

/// @brief Program argument for the minimum time since the reference time.
struct MinDelayMsArg
{
    static constexpr std::string_view name = "--min-delay-ms";
    using type = int;
    static constexpr type default_value = 0;
};

/// @brief Program argument to exit with a failure right after start.
struct FailArg
{
    static constexpr std::string_view name = "--fail";
    using type = bool;
};

std::string_view g_check_file;
int g_min_delay_ms = 0;
}  // namespace

TEST(DelayReadyCondition, StartedAfterDelay)
{
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    std::int64_t reference_ms = 0;

    TEST_STEP("Read reference time")
    {
        std::ifstream file{std::string{g_check_file}};
        ASSERT_TRUE(file >> reference_ms) << "Could not read the reference time from " << g_check_file;
    }

    TEST_STEP("Check time since reference time")
    {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now).count() - reference_ms;
        EXPECT_GE(elapsed, g_min_delay_ms) << "Started " << elapsed << " ms after the reference time";
    }
}

int main(int argc, char** argv)
{
    bool fail = false;
    std::tie(g_check_file, g_min_delay_ms, fail) =
        score::mw::lifecycle::test::ParseArgs<CheckArg, MinDelayMsArg, FailArg>(argc, argv);

    if (fail)
    {
        std::cout << "Exiting with a failure" << std::endl;
        return EXIT_FAILURE;
    }

    int result = EXIT_SUCCESS;
    if (!g_check_file.empty())
    {
        TestRunner::Init("dependent_component");
        result = TestRunner::RunTests();
        // Only report once the result is written, so that the process is not stopped before.
        score::mw::lifecycle::report_running();
    }
    TestRunner::WaitForTermination();
    return result;
}
