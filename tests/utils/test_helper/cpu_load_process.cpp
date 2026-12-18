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
 * and it needs no memory beyond a single double.
 *
 * The CPU load can be configured to run before and/or after the report_running() call.
 * To run the CPU load before calling report_running(), pass --init-time <number of seconds>
 * To run the CPU load after calling report_running(), pass --run-time <number of seconds>
 *
 * With --post-to-semaphore the process posts once to the named semaphore at the very end, after all load stages
 * have finished (or were cut short by SIGTERM/SIGINT). This allows a test to count the processes that have finished.
 *
 * The process will continuously iterate the sequence until the configured time is reached, or a SIGTERM/SIGINT is
 * received. A SIGTERM/SIGINT skips all remaining stages.
 */

#include "tests/utils/test_helper/arg_parser.hpp"
#include "tests/utils/test_helper/named_semaphore.hpp"
#include <score/mw/lifecycle/report_running.h>
#include <score/stop_token.hpp>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>

#include <pthread.h>
#include <signal.h>

// Define types for configurable parameters
using HelpType = bool;
using StepsType = std::uint64_t;
using TimeType = std::uint64_t;
using ReportRunningType = bool;
using DutyCycleType = std::uint32_t;
using PostToSemaphoreType = std::string_view;

// Define default values
static constexpr StepsType DEFAULT_STEPS = 1'000'000;
static constexpr TimeType DEFAULT_TIME_SECONDS = 0;
/// Upper limit for --init-time and --run-time (1 day), which also keeps the deadline arithmetic far from overflow
static constexpr TimeType MAX_TIME_SECONDS = 24U * 60U * 60U;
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

/// @brief Program argument for init time in seconds
struct InitTimeArg
{
    static constexpr std::string_view name = "--init-time";
    using type = TimeType;
    static constexpr type default_value = DEFAULT_TIME_SECONDS;
};

/// @brief Program argument for run time in seconds
struct RunTimeArg
{
    static constexpr std::string_view name = "--run-time";
    using type = TimeType;
    static constexpr type default_value = DEFAULT_TIME_SECONDS;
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

/// @brief Get the signals that should trigger us to stop
/// @return Stop signals
sigset_t stopSignals()
{
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGTERM);
    sigaddset(&signals, SIGINT);
    return signals;
}

/// @brief Waits until `max_time` elapsed or SIGTERM/SIGINT is received, then requests stop.
/// @details The signals must be blocked in all threads, so that they are only consumed here via sigtimedwait.
/// This avoids doing any work in an asynchronous signal handler.
/// @return true if a signal ended the wait, false if the time elapsed (or the wait failed unexpectedly).
bool WaitForTimeoutOrSignal(TimeType max_time, score::cpp::stop_source& stop_source)
{
    const sigset_t signals = stopSignals();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(static_cast<std::int64_t>(max_time));
    bool signalled = false;
    while (true)
    {
        const auto remaining = deadline - std::chrono::steady_clock::now();
        if (remaining <= std::chrono::steady_clock::duration::zero())
        {
            break;
        }
        const auto secs = std::chrono::duration_cast<std::chrono::seconds>(remaining);
        const auto nanos = std::chrono::duration_cast<std::chrono::nanoseconds>(remaining - secs);
        const timespec ts{static_cast<time_t>(secs.count()), static_cast<long>(nanos.count())};
        if (sigtimedwait(&signals, nullptr, &ts) >= 0)
        {
            signalled = true;
            break;
        }
        if (errno != EINTR)
        {
            break;  // timeout (EAGAIN) or unexpected error: stop either way
        }
    }
    stop_source.request_stop();
    return signalled;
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
    for (StepsType i = 0; i < steps; i++)
    {
        if (i % CHECK_INTERVAL == 0)
        {
            if (stop_token.stop_requested())
            {
                return false;
            }
            pacer.Pace(stop_token);
        }
        x = LOGISTIC_R * x * (1.0 - x);
    }
    result = x;
    return true;
}

/// @brief Block SIGTERM & SIGINT
/// @pre Should be called at the start of main(), before any thread is created (threads inherit the mask).
/// @details Blocked signals will be consumed synchronously by the timeout thread using sigtimedwait.
/// @return True if signals were blocked successfully, false if we failed to block.
bool blockSignals()
{
    sigset_t signals = stopSignals();
    return (pthread_sigmask(SIG_BLOCK, &signals, nullptr) == 0);
}

///@brief Run the CPU load
void load(const std::string_view stage_name, const DutyCycleType duty_cycle, const score::cpp::stop_token& stop_token)
{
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

    std::cout << stage_name << " stage complete! Ran " << iteration_count
              << " iterations. Last result: " << last_successful_result << "\n";
}

/// @brief Runs the CPU load for `max_time` seconds, or until SIGTERM/SIGINT is received.
/// @return true if a signal ended the stage (the caller should then skip all remaining stages).
bool run_load_until_stopped(const std::string_view stage_name, const DutyCycleType duty_cycle, TimeType max_time)
{
    if (max_time == 0)
    {
        return false;
    }

    score::cpp::stop_source stop_source;
    score::cpp::stop_token stop_token = stop_source.get_token();

    // Start a thread that waits for the timeout or a SIGTERM/SIGINT and then requests stop
    bool signalled = false;
    std::thread timeout_thread{[&stop_source, &signalled, max_time]() {
        signalled = WaitForTimeoutOrSignal(max_time, stop_source);
    }};

    // Run the CPU load until stopped by the timeout thread
    load(stage_name, duty_cycle, stop_token);
    timeout_thread.join();  // join() synchronizes-with the thread's write to `signalled`
    return signalled;
}

int main(int argc, char** argv)
{
    if (!blockSignals())
    {
        std::fprintf(stderr, "Error: failed to block signals\n");
        return 1;
    }

    const auto parsed = score::mw::lifecycle::test::
        TryParseArgs<HelpArg, InitTimeArg, RunTimeArg, ReportRunningArg, DutyCycleArg, PostToSemaphoreArg>(argc, argv);
    if (!parsed)
    {
        std::fprintf(stderr, "Error: %s\n", parsed.error.c_str());
        return 1;
    }
    const auto& [help, init_time, run_time, report_running_enabled, duty_cycle, semaphore_arg] = *parsed.values;
    // A default-constructed string_view has a null data pointer, so this distinguishes "absent" from "empty".
    const bool post_to_semaphore = semaphore_arg.data() != nullptr;
    const std::string semaphore_name{semaphore_arg};

    if (help)
    {
        std::printf(
            "Usage: ./cpu_load_process [--help] [--init-time <seconds>] [--run-time <seconds>] [--report-running] "
            "[--duty-cycle <1-100>] "
            "[--post-to-semaphore <name>]\n");
        std::printf("  --help            Show this help message\n");
        std::printf(
            "  --init-time       Time in seconds to run CPU load, before report_running() (only valid if "
            "--report-running is set)\n");
        std::printf("  --run-time        Time in seconds to run CPU load, after report_running()\n");
        std::printf(
            "  --report-running  Report running status via LM API (after the init stage, before the run stage)\n");
        std::printf("  --duty-cycle      Target CPU utilization percentage 1-100 (default: %u)\n", DEFAULT_DUTY_CYCLE);
        std::printf("  --post-to-semaphore  Post once to this named semaphore (e.g. /name) at the very end\n");
        return 0;
    }

    if (init_time > MAX_TIME_SECONDS || run_time > MAX_TIME_SECONDS)
    {
        std::fprintf(
            stderr,
            "Error: --init-time and --run-time must not exceed %u seconds.\n",
            static_cast<unsigned>(MAX_TIME_SECONDS));
        return 1;
    }

    if (init_time == 0 && run_time == 0)
    {
        std::fprintf(stderr, "Error: At least one of --init-time and --run-time must be provided, and non-zero.\n");
        return 1;
    }

    if (init_time != 0 && !report_running_enabled)
    {
        std::fprintf(stderr, "Error: --init-time is invalid when --report-running is not used.\n");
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

    std::cout << "CPU load (Total Time = init time + run_time = " << init_time << " + " << run_time << " = "
              << (init_time + run_time) << "s, Duty Cycle = " << duty_cycle << "%)\n";

    // A SIGTERM/SIGINT during a stage skips all remaining stages
    const bool signalled = run_load_until_stopped("Init", duty_cycle, init_time);

    if (!signalled)
    {
        // Report running to Lifecycle Management API if requested
        if (report_running_enabled)
        {
            std::cout << "Reporting running state to LM API...\n";
            score::mw::lifecycle::report_running();
        }

        run_load_until_stopped("Run", duty_cycle, run_time);
    }

    // Signal that this process is done, at the very end
    if (post_to_semaphore && !score::mw::lifecycle::test::PostToNamedSemaphore(semaphore_name))
    {
        return 2;
    }

    return 0;
}
