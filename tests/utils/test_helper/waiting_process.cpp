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
 * ./wait_for_semaphore --semaphore-name <semaphore_name> --expected-count <expected_count> [--timeout-seconds <timeout
 * in seconds>] [--start-from-zero] [--succeed-on-timeout]
 *
 * This process will wait for a named semaphore to reach an expected count, with an optional timeout.
 * We will also optionally clear/delete the semaphore on start.
 * This process can be used with the `counting_process` in order to wait for an expected number of processes to start.
 *
 * Exit codes:
 * - Exit code 0: all `expected_count` posts were observed
 *   (or --succeed-on-timeout was set, and we timed out).
 * - Exit code 1: usage error.
 * - Exit code 2: timed out before `expected_count` posts were observed; the
 *   number of posts actually observed so far is printed to stderr.
 */

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

#include "tests/utils/test_helper/arg_parser.hpp"
#include "tests/utils/test_helper/named_semaphore.hpp"

namespace
{
using score::mw::lifecycle::test::IsValidSemaphoreName;
using score::mw::lifecycle::test::ParseArgs;
using score::mw::lifecycle::test::RemoveNamedSemaphore;
using score::mw::lifecycle::test::WaitForNamedSemaphore;
using score::mw::lifecycle::test::WaitResult;

struct HelpArg
{
    static constexpr std::string_view name = "--help";
    using type = bool;
};

struct SemaphoreNameArg
{
    static constexpr std::string_view name = "--semaphore-name";
    using type = std::string_view;
    static constexpr type default_value{};
};

struct ExpectedCountArg
{
    static constexpr std::string_view name = "--expected-count";
    using type = int;
    static constexpr type default_value = 0;
};

struct TimeoutSecondsArg
{
    static constexpr std::string_view name = "--timeout-seconds";
    using type = int;
    static constexpr type default_value = 10;
};

struct StartFromZeroArg
{
    static constexpr std::string_view name = "--start-from-zero";
    using type = bool;
};

struct SucceedOnTimeoutArg
{
    static constexpr std::string_view name = "--succeed-on-timeout";
    using type = bool;
};

}  // namespace

int main(int argc, char** argv)
{
    const auto [help, semaphore_arg, expected_count_arg, timeout_seconds_arg, start_from_zero, succeed_on_timeout] =
        ParseArgs<
            HelpArg,
            SemaphoreNameArg,
            ExpectedCountArg,
            TimeoutSecondsArg,
            StartFromZeroArg,
            SucceedOnTimeoutArg>(argc, argv);
    const std::string semaphore_name{semaphore_arg};

    if (help)
    {
        std::printf(
            "Usage: ./wait_for_semaphore --semaphore-name <semaphore_name> --expected-count <expected_count> "
            "[--timeout-seconds <timeout in seconds>] [--start-from-zero]\n");
        return 0;
    }

    if (semaphore_name.empty())
    {
        std::fprintf(stderr, "A semaphore name must be provided.\n");
        return 1;
    }

    if (expected_count_arg <= 0)
    {
        std::fprintf(stderr, "Invalid count! An expected count greater than zero must be provided.\n");
        return 1;
    }

    if (timeout_seconds_arg < 0)
    {
        std::fprintf(stderr, "Invalid timeout! The timeout must not be negative.\n");
        return 1;
    }

    if (!IsValidSemaphoreName(semaphore_name))
    {
        std::fprintf(stderr, "Invalid semaphore name! POSIX named semaphores must start with '/'\n");
        return 1;
    }

    if (start_from_zero)
    {
        RemoveNamedSemaphore(semaphore_name);
    }

    const WaitResult result = WaitForNamedSemaphore(
        semaphore_name, static_cast<std::uint64_t>(expected_count_arg), std::chrono::seconds{timeout_seconds_arg});

    switch (result)
    {
        case WaitResult::kReached:
            return 0;
        case WaitResult::kTimedOut:
            return succeed_on_timeout ? 0 : 2;
        case WaitResult::kError:
        default:
            return 1;
    }
}
