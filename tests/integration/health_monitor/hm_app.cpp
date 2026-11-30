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

/// @file  hm_app.cpp
/// @brief Health Monitor test application (C++), driven by the feature integration tests.
///
/// Usage: hm_app_cpp --monitor=heartbeat [--fault=missing|too_frequent]
///        hm_app_cpp --monitor=deadline [--fault=too_early|not_stopped]
///        hm_app_cpp --monitor=logic [--fault=invalid_transition|unknown_state]
///
/// The application builds a Health Monitor with one monitor, reports Running and
/// then reports correctly. On SIGUSR1 it violates the supervision once, as selected
/// by --fault, and reports correctly again afterwards. A failed deadline or logic
/// monitor stays failed, so these scenarios then keep running without it. Without
/// --fault, SIGUSR1 is ignored. SIGTERM and SIGINT end the application. An unknown
/// argument, or a fault of another monitor, ends it with a failure exit code.
///
/// Once it reports correctly, the application writes its PID to the file
/// `<PROCESSIDENTIFIER>.pid` in its working directory, so the test can find it.
/// When it ends because of SIGTERM or SIGINT, it writes its PID to the file
/// `<PROCESSIDENTIFIER>.exited`, so the test can tell a graceful termination from a kill.
///
/// The application uses the native C++ Health Monitor, which logs through mw::log
/// with the configuration of the target. hm_app.rs implements the same behavior in
/// Rust with the Rust Health Monitor; keep both in sync.

#include <score/health_monitor/deadline.h>
#include <score/health_monitor/deadline_monitor.h>
#include <score/health_monitor/deadline_monitor_builder.h>
#include <score/health_monitor/health_monitor.h>
#include <score/health_monitor/health_monitor_builder.h>
#include <score/health_monitor/heartbeat_monitor.h>
#include <score/health_monitor/heartbeat_monitor_builder.h>
#include <score/health_monitor/logic_monitor.h>
#include <score/health_monitor/logic_monitor_builder.h>
#include <score/health_monitor/tag.h>
#include <score/health_monitor/time_range.h>
#include <score/mw/lifecycle/report_running.h>

#include <unistd.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace
{
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

// Health Monitor configuration, identical in hm_app.rs.
constexpr auto kInternalProcessingCycle = 10ms;
constexpr auto kSupervisorApiCycle = 50ms;

// The maxima tolerate a stall of the whole target of about 1 s: the regular
// period or work plus 1 s plus one internal cycle stays below the maximum.
// The short internal cycle keeps a heartbeat unevaluated for at most 10 ms, which
// makes it unlikely that a stall puts it and the next one into one evaluation.

// Heartbeat scenario: a heartbeat every 200 ms, allowed range 100 ms to 1500 ms.
constexpr auto kHeartbeatMin = 100ms;
constexpr auto kHeartbeatMax = 1500ms;
constexpr auto kHeartbeatPeriod = 200ms;
// Fault `missing`: no heartbeat for longer than the maximum of the range plus the alive timeout of
// the Launch Manager, so the Launch Manager detects it before the heartbeats resume.
constexpr auto kHeartbeatPause = 4000ms;
// Fault `too_frequent`: an additional heartbeat shortly after a regular one, more often than the range
// allows.
constexpr auto kHeartbeatTooFrequentDelay = 20ms;

// Deadline scenario: a deadline around 200 ms of work, allowed range 100 ms to 1500 ms.
constexpr auto kDeadlineMin = 100ms;
constexpr auto kDeadlineMax = 1500ms;
constexpr auto kDeadlineWork = 200ms;
// Fault `too_early`: the work is skipped, the deadline stops right after its start.
constexpr auto kDeadlineTooEarlyWork = 0ms;
// Fault `not_stopped`: the deadline is never stopped.

// Logic scenario: the states `idle`, `working` and `reporting` in this cycle, one
// transition every 100 ms. The logic monitor has no timing, so a stall cannot fail it.
constexpr auto kLogicStepPeriod = 100ms;
// Fault `invalid_transition`: one transition skips the next state of the cycle.
// Fault `unknown_state`: one transition goes to a state that is not in the graph. No transition
// follows, so only the unknown state can lead to a detection.

// Longest single sleep while an exit may be requested. The Launch Manager kills an application that
// does not end within `shutdown_timeout_ms` (1000 ms in config.json) after SIGTERM, so the graceful
// path must stay reachable well within that time. The other sleeps of the scenarios are at most 200 ms.
constexpr auto kMaxSleepSlice = 50ms;

// Files written to the working directory, named `<PROCESSIDENTIFIER><suffix>`.
constexpr std::string_view kPidFileSuffix{".pid"};
constexpr std::string_view kExitedFileSuffix{".exited"};

constexpr std::string_view kMonitorOption{"--monitor"};
constexpr std::string_view kFaultOption{"--fault"};

std::atomic<bool> g_exit_requested{false};
std::atomic<bool> g_fault_requested{false};

extern "C" void HandleSignal(int signal)
{
    if (signal == SIGUSR1)
    {
        g_fault_requested = true;
    }
    else
    {
        g_exit_requested = true;
    }
}

/// @brief Sleeps for `duration` in slices of at most kMaxSleepSlice and returns early on SIGTERM or SIGINT.
/// @note std::this_thread::sleep_for() resumes after a signal, so a single long sleep would hide SIGTERM.
void SleepUnlessExitRequested(const std::chrono::milliseconds duration)
{
    const auto end{Clock::now() + duration};
    while (!g_exit_requested && (Clock::now() < end))
    {
        std::this_thread::sleep_for(std::min<Clock::duration>(kMaxSleepSlice, end - Clock::now()));
    }
}

/// @brief Command line options, each given as `--name=value` or `--name value`.
struct Args
{
    std::optional<std::string_view> monitor;
    std::optional<std::string_view> fault;
};

/// @brief Parses the command line like clap in hm_app.rs.
/// @return std::nullopt for an unknown, repeated or incomplete option.
std::optional<Args> ParseArgs(const int argc, char** argv)
{
    Args args{};
    for (int i{1}; i < argc; ++i)
    {
        const std::string_view arg{argv[i]};
        const std::string_view name{arg.substr(0, arg.find('='))};
        std::optional<std::string_view>* option{nullptr};
        if (name == kMonitorOption)
        {
            option = &args.monitor;
        }
        else if (name == kFaultOption)
        {
            option = &args.fault;
        }
        if ((option == nullptr) || option->has_value())
        {
            return std::nullopt;
        }
        if (name.size() < arg.size())
        {
            *option = arg.substr(name.size() + 1U);
        }
        else if ((i + 1) < argc)
        {
            ++i;
            *option = std::string_view{argv[i]};
        }
        else
        {
            return std::nullopt;
        }
    }
    return args;
}

enum class HeartbeatFault
{
    kNone,
    kMissing,
    kTooFrequent,
};

std::optional<HeartbeatFault> ParseHeartbeatFault(const std::optional<std::string_view> fault)
{
    if (!fault.has_value())
    {
        return HeartbeatFault::kNone;
    }
    if (fault.value() == "missing")
    {
        return HeartbeatFault::kMissing;
    }
    if (fault.value() == "too_frequent")
    {
        return HeartbeatFault::kTooFrequent;
    }
    return std::nullopt;
}

enum class DeadlineFault
{
    kNone,
    kTooEarly,
    kNotStopped,
};

std::optional<DeadlineFault> ParseDeadlineFault(const std::optional<std::string_view> fault)
{
    if (!fault.has_value())
    {
        return DeadlineFault::kNone;
    }
    if (fault.value() == "too_early")
    {
        return DeadlineFault::kTooEarly;
    }
    if (fault.value() == "not_stopped")
    {
        return DeadlineFault::kNotStopped;
    }
    return std::nullopt;
}

enum class LogicFault
{
    kNone,
    kInvalidTransition,
    kUnknownState,
};

std::optional<LogicFault> ParseLogicFault(const std::optional<std::string_view> fault)
{
    if (!fault.has_value())
    {
        return LogicFault::kNone;
    }
    if (fault.value() == "invalid_transition")
    {
        return LogicFault::kInvalidTransition;
    }
    if (fault.value() == "unknown_state")
    {
        return LogicFault::kUnknownState;
    }
    return std::nullopt;
}

/// @brief Writes the PID to `<PROCESSIDENTIFIER><suffix>` atomically, so the test never reads a partial file.
bool WritePidToFile(const std::string_view suffix)
{
    const char* identifier{std::getenv("PROCESSIDENTIFIER")};
    if (identifier == nullptr)
    {
        std::cerr << "PROCESSIDENTIFIER is not set" << std::endl;
        return false;
    }
    const std::string file{std::string{identifier} + std::string{suffix}};
    const std::string tmp_file{file + ".tmp"};
    {
        std::ofstream out{tmp_file};
        out << getpid() << '\n';
        if (!out)
        {
            std::cerr << "Couldn't write " << tmp_file << std::endl;
            return false;
        }
    }
    if (std::rename(tmp_file.c_str(), file.c_str()) != 0)
    {
        std::cerr << "Couldn't rename " << tmp_file << " to " << file << std::endl;
        return false;
    }
    return true;
}

int RunHeartbeatScenario(const HeartbeatFault fault)
{
    using namespace score::health_monitor;

    constexpr MonitorTag kMonitorTag{"hm_app_heartbeat"};
    auto health_monitor_result{
        HealthMonitorBuilder{}
            .AddHeartbeatMonitor(kMonitorTag, HeartbeatMonitorBuilder{TimeRange{kHeartbeatMin, kHeartbeatMax}})
            .WithInternalProcessingCycle(kInternalProcessingCycle)
            .WithSupervisorApiCycle(kSupervisorApiCycle)
            .Build()};
    if (!health_monitor_result.has_value())
    {
        std::cerr << "Couldn't build the Health Monitor: " << health_monitor_result.error() << std::endl;
        return EXIT_FAILURE;
    }
    const auto health_monitor{std::move(health_monitor_result).value()};

    auto monitor_result{health_monitor->GetHeartbeatMonitor(kMonitorTag)};
    if (!monitor_result.has_value())
    {
        std::cerr << "Couldn't get the heartbeat monitor: " << monitor_result.error() << std::endl;
        return EXIT_FAILURE;
    }
    const auto monitor{std::move(monitor_result).value()};

    const auto start_result{health_monitor->Start()};
    if (!start_result.has_value())
    {
        std::cerr << "Couldn't start the Health Monitor: " << start_result.error() << std::endl;
        return EXIT_FAILURE;
    }
    // The first heartbeat is expected within the range, counted from the start of the Health Monitor.
    auto next_heartbeat{Clock::now() + kHeartbeatPeriod};
    score::mw::lifecycle::report_running();
    if (!WritePidToFile(kPidFileSuffix))
    {
        return EXIT_FAILURE;
    }

    while (!g_exit_requested)
    {
        std::this_thread::sleep_until(next_heartbeat);
        const bool inject_fault{g_fault_requested.exchange(false) && (fault != HeartbeatFault::kNone)};

        if (inject_fault && (fault == HeartbeatFault::kMissing))
        {
            std::cout << "hm_app: fault injected: missing" << std::endl;
            SleepUnlessExitRequested(kHeartbeatPause);
        }

        monitor->Heartbeat();

        if (inject_fault && (fault == HeartbeatFault::kTooFrequent))
        {
            std::cout << "hm_app: fault injected: too_frequent" << std::endl;
            std::this_thread::sleep_for(kHeartbeatTooFrequentDelay);
            monitor->Heartbeat();
        }

        next_heartbeat = Clock::now() + kHeartbeatPeriod;
    }
    // Only reached on SIGTERM or SIGINT: a killed application never writes this file.
    return WritePidToFile(kExitedFileSuffix) ? EXIT_SUCCESS : EXIT_FAILURE;
}

int RunDeadlineScenario(const DeadlineFault fault)
{
    using namespace score::health_monitor;

    constexpr MonitorTag kMonitorTag{"hm_app_deadline"};
    constexpr DeadlineTag kDeadlineTag{"hm_app_work"};
    auto health_monitor_result{
        HealthMonitorBuilder{}
            .AddDeadlineMonitor(
                kMonitorTag, DeadlineMonitorBuilder{}.AddDeadline(kDeadlineTag, TimeRange{kDeadlineMin, kDeadlineMax}))
            .WithInternalProcessingCycle(kInternalProcessingCycle)
            .WithSupervisorApiCycle(kSupervisorApiCycle)
            .Build()};
    if (!health_monitor_result.has_value())
    {
        std::cerr << "Couldn't build the Health Monitor: " << health_monitor_result.error() << std::endl;
        return EXIT_FAILURE;
    }
    const auto health_monitor{std::move(health_monitor_result).value()};

    auto monitor_result{health_monitor->GetDeadlineMonitor(kMonitorTag)};
    if (!monitor_result.has_value())
    {
        std::cerr << "Couldn't get the deadline monitor: " << monitor_result.error() << std::endl;
        return EXIT_FAILURE;
    }
    const auto monitor{std::move(monitor_result).value()};

    auto deadline_result{monitor->GetDeadline(kDeadlineTag)};
    if (!deadline_result.has_value())
    {
        std::cerr << "Couldn't get the deadline: " << deadline_result.error() << std::endl;
        return EXIT_FAILURE;
    }
    const auto deadline{std::move(deadline_result).value()};

    const auto start_result{health_monitor->Start()};
    if (!start_result.has_value())
    {
        std::cerr << "Couldn't start the Health Monitor: " << start_result.error() << std::endl;
        return EXIT_FAILURE;
    }
    score::mw::lifecycle::report_running();
    if (!WritePidToFile(kPidFileSuffix))
    {
        return EXIT_FAILURE;
    }

    while (!g_exit_requested)
    {
        const bool inject_fault{g_fault_requested.exchange(false) && (fault != DeadlineFault::kNone)};

        auto handle_result{deadline->Start()};
        if (!handle_result.has_value())
        {
            // A failed deadline stays failed: keep running until the Launch Manager ends the application.
            std::cout << "hm_app: deadline start failed: " << handle_result.error() << std::endl;
            std::this_thread::sleep_for(kDeadlineWork);
            continue;
        }
        DeadlineHandle handle{std::move(handle_result).value()};

        if (inject_fault && (fault == DeadlineFault::kNotStopped))
        {
            std::cout << "hm_app: fault injected: not_stopped" << std::endl;
            // Never destroyed, so the deadline is never stopped, like std::mem::forget in hm_app.rs.
            static_cast<void>(new DeadlineHandle{std::move(handle)});
            std::this_thread::sleep_for(kDeadlineWork);
            continue;
        }

        auto work{kDeadlineWork};
        if (inject_fault && (fault == DeadlineFault::kTooEarly))
        {
            std::cout << "hm_app: fault injected: too_early" << std::endl;
            work = kDeadlineTooEarlyWork;
        }
        std::this_thread::sleep_for(work);
        handle.Stop();
    }
    // Only reached on SIGTERM or SIGINT: a killed application never writes this file.
    return WritePidToFile(kExitedFileSuffix) ? EXIT_SUCCESS : EXIT_FAILURE;
}

int RunLogicScenario(const LogicFault fault)
{
    using namespace score::health_monitor;

    constexpr MonitorTag kMonitorTag{"hm_app_logic"};
    constexpr std::array<StateTag, 3> kStates{{StateTag{"idle"}, StateTag{"working"}, StateTag{"reporting"}}};
    constexpr StateTag kUnknownState{"unknown"};
    const std::array<StateTag, 1> from_idle{{kStates[1]}};
    const std::array<StateTag, 1> from_working{{kStates[2]}};
    const std::array<StateTag, 1> from_reporting{{kStates[0]}};
    auto health_monitor_result{HealthMonitorBuilder{}
                                   .AddLogicMonitor(
                                       kMonitorTag,
                                       LogicMonitorBuilder{kStates[0]}
                                           .AddState(kStates[0], from_idle)
                                           .AddState(kStates[1], from_working)
                                           .AddState(kStates[2], from_reporting))
                                   .WithInternalProcessingCycle(kInternalProcessingCycle)
                                   .WithSupervisorApiCycle(kSupervisorApiCycle)
                                   .Build()};
    if (!health_monitor_result.has_value())
    {
        std::cerr << "Couldn't build the Health Monitor: " << health_monitor_result.error() << std::endl;
        return EXIT_FAILURE;
    }
    const auto health_monitor{std::move(health_monitor_result).value()};

    auto monitor_result{health_monitor->GetLogicMonitor(kMonitorTag)};
    if (!monitor_result.has_value())
    {
        std::cerr << "Couldn't get the logic monitor: " << monitor_result.error() << std::endl;
        return EXIT_FAILURE;
    }
    const auto monitor{std::move(monitor_result).value()};

    const auto start_result{health_monitor->Start()};
    if (!start_result.has_value())
    {
        std::cerr << "Couldn't start the Health Monitor: " << start_result.error() << std::endl;
        return EXIT_FAILURE;
    }
    score::mw::lifecycle::report_running();
    if (!WritePidToFile(kPidFileSuffix))
    {
        return EXIT_FAILURE;
    }

    std::size_t current{0U};
    bool transitions_reported{true};
    while (!g_exit_requested)
    {
        std::this_thread::sleep_for(kLogicStepPeriod);
        const bool inject_fault{g_fault_requested.exchange(false) && (fault != LogicFault::kNone)};
        if (!transitions_reported)
        {
            continue;
        }

        std::size_t next{(current + 1U) % kStates.size()};
        StateTag target{kStates[next]};
        if (inject_fault && (fault == LogicFault::kInvalidTransition))
        {
            std::cout << "hm_app: fault injected: invalid_transition" << std::endl;
            next = (current + 2U) % kStates.size();
            target = kStates[next];
        }
        if (inject_fault && (fault == LogicFault::kUnknownState))
        {
            std::cout << "hm_app: fault injected: unknown_state" << std::endl;
            target = kUnknownState;
            transitions_reported = false;
        }

        const auto transition_result{monitor->Transition(target)};
        if (!transition_result.has_value())
        {
            // A failed logic monitor stays failed: keep running until the Launch Manager ends the application.
            std::cout << "hm_app: transition failed: " << transition_result.error() << std::endl;
            continue;
        }
        current = next;
    }
    // Only reached on SIGTERM or SIGINT: a killed application never writes this file.
    return WritePidToFile(kExitedFileSuffix) ? EXIT_SUCCESS : EXIT_FAILURE;
}

void PrintUsage()
{
    std::cerr << "Usage: hm_app_cpp --monitor=heartbeat [--fault=missing|too_frequent]\n"
              << "       hm_app_cpp --monitor=deadline [--fault=too_early|not_stopped]\n"
              << "       hm_app_cpp --monitor=logic [--fault=invalid_transition|unknown_state]" << std::endl;
}

}  // namespace

int main(int argc, char** argv)
{
    std::signal(SIGUSR1, HandleSignal);
    std::signal(SIGTERM, HandleSignal);
    std::signal(SIGINT, HandleSignal);

    const auto args{ParseArgs(argc, argv)};
    if (args.has_value() && (args->monitor == std::string_view{"heartbeat"}))
    {
        const auto fault{ParseHeartbeatFault(args->fault)};
        if (fault.has_value())
        {
            return RunHeartbeatScenario(fault.value());
        }
    }
    if (args.has_value() && (args->monitor == std::string_view{"deadline"}))
    {
        const auto fault{ParseDeadlineFault(args->fault)};
        if (fault.has_value())
        {
            return RunDeadlineScenario(fault.value());
        }
    }
    if (args.has_value() && (args->monitor == std::string_view{"logic"}))
    {
        const auto fault{ParseLogicFault(args->fault)};
        if (fault.has_value())
        {
            return RunLogicScenario(fault.value());
        }
    }

    PrintUsage();
    return EXIT_FAILURE;
}
