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
 * This process will act as a CPU load.
 * This is useful for performance testing, where a realistic CPU load is required
 * to represent a real world calculation. CPU utilization is controlled by the duty cycle argument.
 *
 * For the CPU load, we iterate the logistic map:
 *   x' = r * x * (1 - x)
 * configured with (r = 3.99), which exhibits chaotic behaviour.
 * This unpredictability is good for avoiding compiler optimizations.
 * Each step depends on the previous one, so the work cannot be vectorized, parallelized or replaced,
 * and it needs very little memory. This algorithm loads the CPU with floating point operations.
 *
 * With --post-to-semaphore the process posts once to the named semaphore after it is up (after reporting running,
 * if requested) and before the load starts. This allows a test to count the processes that have been started.
 *
 * The process will continuously iterate the sequence until the timeout is reached (--timeout)
 * or a SIGTERM/SIGINT is received.
 */

#include "tests/utils/test_helper/arg_parser.hpp"
#include "tests/utils/test_helper/named_semaphore.hpp"
#include <score/mw/lifecycle/report_running.h>
#include <score/stop_token.hpp>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <iostream>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

// Define types for configurable parameters
using HelpType = bool;
using StepsType = std::uint64_t;
using TimeoutType = std::uint64_t;
using ReportRunningType = bool;
using DutyCycleType = std::uint32_t;
using PostToSemaphoreType = std::string_view;

// Define default values
static constexpr StepsType DEFAULT_STEPS = 1'000'000;
static constexpr TimeoutType DEFAULT_TIMEOUT_SECONDS = 0;
static constexpr DutyCycleType DEFAULT_DUTY_CYCLE = 100;
static constexpr double LOGISTIC_R = 3.99;
static constexpr double LOGISTIC_SEED = 0.123456789;

namespace
{
/// @brief Program argument for help menu
struct HelpArg
{
    static constexpr std::string_view name = "--help";
    using type = HelpType;
};

/// @brief Program argument for timeout in seconds
struct TimeoutArg
{
    static constexpr std::string_view name = "--timeout";
    using type = TimeoutType;
    static constexpr type default_value = DEFAULT_TIMEOUT_SECONDS;
};

/// @brief Program argument to report running state using LM API
struct ReportRunningArg
{
    static constexpr std::string_view name = "--report-running";
    using type = ReportRunningType;
};

/// @brief Program argument for duty cycle percentage (1 to 100)
struct DutyCycleArg
{
    static constexpr std::string_view name = "--duty-cycle";
    using type = DutyCycleType;
    static constexpr type default_value = DEFAULT_DUTY_CYCLE;
};

/// @brief Program argument for the named semaphore to post to once the process is up
struct PostToSemaphoreArg
{
    static constexpr std::string_view name = "--post-to-semaphore";
    using type = PostToSemaphoreType;
    static constexpr type default_value{};
};

score::cpp::stop_source* global_stop_source = nullptr;
std::condition_variable cv_shutdown;
std::mutex mutex_shutdown;

/// @brief Signal handler callback
void signal_handler(int)
{
    if (global_stop_source != nullptr)
    {
        global_stop_source->request_stop();
    }
}
}  // namespace

/// @brief Holds the process at `duty_cycle` percent of one core by working and sleeping in short slices.
class DutyCyclePacer
{
  public:
    explicit DutyCyclePacer(DutyCycleType duty_cycle)
        : busy_per_slice_{SLICE * duty_cycle / 100}, slice_start_{std::chrono::steady_clock::now()}
    {
    }

    /// @brief Called often by the load. Sleeps once the busy part of the current slice is used up.
    void Pace(const score::cpp::stop_token& stop_token)
    {
        if (busy_per_slice_ >= SLICE)
        {
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now - slice_start_ < busy_per_slice_)
        {
            return;
        }
        const auto slice_end = slice_start_ + SLICE;
        while (!stop_token.stop_requested() && std::chrono::steady_clock::now() < slice_end)
        {
            std::this_thread::sleep_for(std::chrono::microseconds{500});
        }
        slice_start_ = slice_end;
    }

  private:
    static constexpr std::chrono::microseconds SLICE{10000};
    std::chrono::microseconds busy_per_slice_;
    std::chrono::steady_clock::time_point slice_start_;
};

/// @brief Iterates the logistic map `n` times and returns the new state.
/// @details Kept out of line on purpose. Inlined into the caller, GCC keeps x in a stack slot (because x is live across
/// the pacing calls) and every iteration pays a store-forward. As a separate function x lives in a register, so the
/// load is a pure FP dependency chain.
__attribute__((noinline)) static double IterateLogisticMap(double x, StepsType n)
{
    for (StepsType i = 0; i < n; i++)
    {
        x = LOGISTIC_R * x * (1.0 - x);
    }
    return x;
}

/// @brief Iterates the logistic map for `steps` steps, starting from a fixed seed.
/// @details Pacing is checked every CHECK_INTERVAL steps to keep the overhead of the clock reads negligible.
/// @return true if all steps completed, false if stopped early. The final state is written to `result`.
bool calcChaoticSequence(
    StepsType steps,
    const score::cpp::stop_token& stop_token,
    DutyCyclePacer& pacer,
    double& result)
{
    constexpr StepsType CHECK_INTERVAL = 1024;
    double x = LOGISTIC_SEED;
    StepsType i = 0;
    while (i < steps)
    {
        if (stop_token.stop_requested())
        {
            return false;
        }
        pacer.Pace(stop_token);
        const StepsType end = std::min(steps, i + CHECK_INTERVAL);
        x = IterateLogisticMap(x, end - i);
        i = end;
    }
    result = x;
    return true;
}

int main(int argc, char** argv)
{
    std::signal(SIGTERM, signal_handler);
    std::signal(SIGINT, signal_handler);

    auto [help, timeout_seconds, report_running_enabled, duty_cycle, semaphore_arg] =
        score::mw::lifecycle::test::ParseArgs<HelpArg, TimeoutArg, ReportRunningArg, DutyCycleArg, PostToSemaphoreArg>(
            argc, argv);
    // A default-constructed string_view has a null data pointer, so this distinguishes "absent" from "empty".
    const bool post_to_semaphore = semaphore_arg.data() != nullptr;
    const std::string semaphore_name{semaphore_arg};

    if (help)
    {
        std::printf(
            "Usage: ./cpu_load_process [--help] [--timeout <seconds>] [--report-running] [--duty-cycle <1-100>] "
            "[--post-to-semaphore <name>]\n");
        std::printf("  --help            Show this help message\n");
        std::printf("  --timeout         Timeout in seconds (required, must be greater than zero)\n");
        std::printf("  --report-running  Report running status via LM API before execution\n");
        std::printf("  --duty-cycle      Target CPU utilization percentage 1-100 (default: %u)\n", DEFAULT_DUTY_CYCLE);
        std::printf("  --post-to-semaphore  Post once to this named semaphore (e.g. /name) once the process is up\n");
        return 0;
    }

    if (timeout_seconds == 0)
    {
        std::fprintf(stderr, "Error: Timeout must be provided, and greater than zero.\n");
        return 1;
    }

    // Validate duty cycle limits
    if (duty_cycle < 1 || duty_cycle > 100)
    {
        std::fprintf(stderr, "Error: --duty-cycle must be an integer between 1 and 100\n");
        return 1;
    }

    if (post_to_semaphore && !score::mw::lifecycle::test::IsValidSemaphoreName(semaphore_name))
    {
        std::fprintf(stderr, "Error: --post-to-semaphore needs a name that starts with '/'\n");
        return 1;
    }

    // Report running to Lifecycle Management API if requested before starting any load
    if (report_running_enabled)
    {
        std::cout << "Reporting running state to LM API...\n";
        score::mw::lifecycle::report_running();
    }

    // Signal that this process is up, before the load starts
    if (post_to_semaphore && !score::mw::lifecycle::test::PostToNamedSemaphore(semaphore_name))
    {
        return 2;
    }

    score::cpp::stop_source stop_source;
    score::cpp::stop_token stop_token = stop_source.get_token();
    global_stop_source = &stop_source;

    std::thread timeout_thread;

    std::cout << "CPU load (Timeout = " << timeout_seconds << "s, Duty Cycle = " << duty_cycle << "%)\n";

    // Start a thread that sleeps adaptively and requests stop
    timeout_thread = std::thread([&stop_source, stop_token, timeout_seconds]() {
        std::unique_lock<std::mutex> lock(mutex_shutdown);
        // Wait up to timeout_seconds OR until notified via signal handler
        cv_shutdown.wait_for(lock, std::chrono::seconds(timeout_seconds), [&stop_token]() {
            return stop_token.stop_requested();
        });
        stop_source.request_stop();
    });

    // By defining this as volatile, we force the compiler to write to this variable each iteration,
    // preventing the entire calculation being optimized away
    volatile double last_successful_result = 0.0;
    std::uint64_t iteration_count = 0U;
    DutyCyclePacer pacer{duty_cycle};

    // Continuously iterate the sequence until timeout, or SIGTERM/SIGINT is received
    while (!stop_token.stop_requested())
    {
        double result = 0.0;
        if (calcChaoticSequence(DEFAULT_STEPS, stop_token, pacer, result))
        {
            last_successful_result = result;
            iteration_count++;
        }
    }

    // Reset signal handlers to default behaviour
    std::signal(SIGTERM, SIG_DFL);
    std::signal(SIGINT, SIG_DFL);
    global_stop_source = nullptr;
    cv_shutdown.notify_all();

    if (timeout_thread.joinable())
    {
        timeout_thread.join();
    }

    std::cout << "\nDone! Completed " << iteration_count << " iterations. Last result: " << last_successful_result
              << "\n";

    return 0;
}
