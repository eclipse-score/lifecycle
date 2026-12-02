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
 * ./counting_process [--help] [--report-running] [--post-to-semaphore=<name>] [--wait-for-termination]
 *
 * This process will optionally post to a semaphore and also optionally report running.
 * This is designed to for hand-in-hand with the waiting_process, which can be used to wait
 * for a named semaphore to reach a certain value.
 * With --wait-for-termination the process keeps running afterwards until it receives SIGTERM or SIGINT.
 *
 * Exit codes:
 * - Exit code 0: Semaphore was posted to successfully.
 * - Exit code 1: usage error.
 * - Exit code 2: Failure posting to semaphore or waiting for termination.
 */
#include <fcntl.h>
#include <score/mw/lifecycle/report_running.h>
#include <semaphore.h>
#include <signal.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

#include "tests/utils/test_helper/arg_parser.hpp"

namespace
{
using score::mw::lifecycle::test::ParseArgs;

struct HelpArg
{
    static constexpr std::string_view name = "--help";
    using type = bool;
};

struct ReportRunningArg
{
    static constexpr std::string_view name = "--report-running";
    using type = bool;
};

struct PostToSemaphoreArg
{
    static constexpr std::string_view name = "--post-to-semaphore";
    using type = std::string_view;
    static constexpr type default_value{};
};

struct WaitForTerminationArg
{
    static constexpr std::string_view name = "--wait-for-termination";
    using type = bool;
};

/**
 * @brief Posts to a named POSIX semaphore, creating it if it doesn't exist
 * @param semaphore_name The name of the semaphore to post to
 */
[[nodiscard]] int post_to_named_semaphore(const std::string& semaphore_name)
{
    // O_CREAT with an initial value of 0: the first process to get here
    // creates the semaphore, every later one just re-opens the same one by
    // name. 0666 permissions so any process (regardless of which user the
    // supervisor configures it to run as) can post to and wait on it.
    sem_t* const semaphore = ::sem_open(semaphore_name.c_str(), O_CREAT, 0666, 0);
    if (semaphore == SEM_FAILED)
    {
        std::fprintf(
            stderr,
            "post_to_named_semaphore: sem_open(\"%s\") failed: %s\n",
            semaphore_name.c_str(),
            std::strerror(errno));
        return 2;
    }

    if (::sem_post(semaphore) != 0)
    {
        std::fprintf(
            stderr,
            "post_to_named_semaphore: sem_post(\"%s\") failed: %s\n",
            semaphore_name.c_str(),
            std::strerror(errno));
        static_cast<void>(::sem_close(semaphore));
        return 2;
    }

    static_cast<void>(::sem_close(semaphore));

    return 0;
}

/**
 * @brief Blocks SIGTERM and SIGINT, so that they can only be received through wait_for_termination()
 * @param signals Set to fill with the blocked signals
 * @return 0 on success, 2 on failure
 */
[[nodiscard]] int block_termination_signals(sigset_t& signals)
{
    static_cast<void>(::sigemptyset(&signals));
    static_cast<void>(::sigaddset(&signals, SIGTERM));
    static_cast<void>(::sigaddset(&signals, SIGINT));
    const int result = ::pthread_sigmask(SIG_BLOCK, &signals, nullptr);
    if (result != 0)
    {
        std::fprintf(stderr, "block_termination_signals: pthread_sigmask failed: %s\n", std::strerror(result));
        return 2;
    }
    return 0;
}

/**
 * @brief Waits without polling until one of the blocked termination signals is received
 * @param signals The signals blocked by block_termination_signals()
 * @return 0 on success, 2 on failure
 */
[[nodiscard]] int wait_for_termination(const sigset_t& signals)
{
    int received_signal = 0;
    const int result = ::sigwait(&signals, &received_signal);
    if (result != 0)
    {
        std::fprintf(stderr, "wait_for_termination: sigwait failed: %s\n", std::strerror(result));
        return 2;
    }
    return 0;
}

}  // namespace

/**
 * @brief Test helper process that can report running status and post to a named semaphore
 * @param argc Argument count
 * @param argv Argument values
 * @return 0 on success, 1 on invalid arguments
 */
int main(int argc, char* argv[])
{
    const auto [help, report_running, semaphore_arg, wait_for_termination_requested] =
        ParseArgs<HelpArg, ReportRunningArg, PostToSemaphoreArg, WaitForTerminationArg>(argc, argv);
    // A default-constructed string_view has a null data pointer, so this distinguishes "absent" from "empty".
    const bool post_to_semaphore = semaphore_arg.data() != nullptr;
    const std::string semaphore_name{semaphore_arg};

    if (!(help || report_running || post_to_semaphore || wait_for_termination_requested))
    {
        std::fprintf(stderr, "Invalid arguments! Must provide at least one option.\n");
        return 1;
    }

    if (post_to_semaphore && (semaphore_name.empty() || semaphore_name[0] != '/'))
    {
        std::fprintf(stderr, "Invalid semaphore name! Must be non-empty and start with '/'\n");
        return 1;
    }

    if (help)
    {
        std::printf(
            "Usage: ./counting_process [--help] [--report-running] [--post-to-semaphore=<name>] "
            "[--wait-for-termination]\n");
        return 0;
    }

    // Block the termination signals before anything else, so that a SIGTERM which arrives early is not lost.
    sigset_t termination_signals{};
    if (wait_for_termination_requested && (block_termination_signals(termination_signals) != 0))
    {
        return 2;
    }

    if (report_running)
    {
        score::mw::lifecycle::report_running();
    }

    if (post_to_semaphore)
    {
        const int post_result = post_to_named_semaphore(semaphore_name);
        if (post_result != 0)
        {
            return post_result;
        }
    }

    if (wait_for_termination_requested)
    {
        return wait_for_termination(termination_signals);
    }

    return 0;
}
