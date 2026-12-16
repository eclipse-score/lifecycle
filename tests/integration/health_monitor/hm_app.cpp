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

// Health Monitor test application; the scenarios are in scenarios.cpp.
//
// Usage: hm_app_cpp --monitor=heartbeat [--fault=missing|too_frequent]
//        hm_app_cpp --monitor=deadline [--fault=too_early|not_stopped]
//        hm_app_cpp --monitor=logic [--fault=invalid_transition|unknown_state]
//
// SIGUSR1: violate the supervision once, as --fault selects.
// SIGTERM, SIGINT: end the application.
// `<PROCESSIDENTIFIER>.pid` holds the PID once the application reports Running.
// `<PROCESSIDENTIFIER>.exited` appears only on SIGTERM or SIGINT, so a killed application leaves none.
// hm_app.rs does the same in Rust; keep both in sync.

#include "tests/integration/health_monitor/scenarios.h"

#include <score/mw/lifecycle/report_running.h>

#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

namespace
{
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

// Writes a temporary file and renames it, so the test never reads a partial file.
bool WritePidToFile(const std::string_view suffix)
{
    const char* identifier{std::getenv("PROCESSIDENTIFIER")};
    if (identifier == nullptr)
    {
        std::cerr << "PROCESSIDENTIFIER is not set" << std::endl;
        return false;
    }
    const std::string file{std::string{identifier} + std::string{suffix}};
    const std::string temporary_file{file + ".tmp"};
    {
        std::ofstream out{temporary_file};
        out << getpid() << '\n';
        if (!out)
        {
            std::cerr << "Couldn't write " << temporary_file << std::endl;
            return false;
        }
    }
    if (std::rename(temporary_file.c_str(), file.c_str()) != 0)
    {
        std::cerr << "Couldn't rename " << temporary_file << " to " << file << std::endl;
        return false;
    }
    return true;
}

struct Args
{
    std::optional<std::string_view> monitor;
    std::optional<std::string_view> fault;
};

// Accepts the same command line as clap in hm_app.rs.
std::optional<Args> ParseArgs(const int argc, char** argv)
{
    Args args{};
    for (int i{1}; i < argc; ++i)
    {
        const std::string_view argument{argv[i]};
        const std::string_view name{argument.substr(0, argument.find('='))};
        std::optional<std::string_view>* option{nullptr};
        if (name == "--monitor")
        {
            option = &args.monitor;
        }
        else if (name == "--fault")
        {
            option = &args.fault;
        }
        if ((option == nullptr) || option->has_value())
        {
            return std::nullopt;
        }
        if (name.size() < argument.size())
        {
            *option = argument.substr(name.size() + 1U);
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

std::optional<hm_app::HeartbeatFault> ParseHeartbeatFault(const std::optional<std::string_view> fault)
{
    if (!fault.has_value())
    {
        return hm_app::HeartbeatFault::kNone;
    }
    if (fault.value() == "missing")
    {
        return hm_app::HeartbeatFault::kMissing;
    }
    if (fault.value() == "too_frequent")
    {
        return hm_app::HeartbeatFault::kTooFrequent;
    }
    return std::nullopt;
}

std::optional<hm_app::DeadlineFault> ParseDeadlineFault(const std::optional<std::string_view> fault)
{
    if (!fault.has_value())
    {
        return hm_app::DeadlineFault::kNone;
    }
    if (fault.value() == "too_early")
    {
        return hm_app::DeadlineFault::kTooEarly;
    }
    if (fault.value() == "not_stopped")
    {
        return hm_app::DeadlineFault::kNotStopped;
    }
    return std::nullopt;
}

std::optional<hm_app::LogicFault> ParseLogicFault(const std::optional<std::string_view> fault)
{
    if (!fault.has_value())
    {
        return hm_app::LogicFault::kNone;
    }
    if (fault.value() == "invalid_transition")
    {
        return hm_app::LogicFault::kInvalidTransition;
    }
    if (fault.value() == "unknown_state")
    {
        return hm_app::LogicFault::kUnknownState;
    }
    return std::nullopt;
}

void PrintUsage()
{
    std::cerr << "Usage: hm_app_cpp --monitor=heartbeat [--fault=missing|too_frequent]\n"
              << "       hm_app_cpp --monitor=deadline [--fault=too_early|not_stopped]\n"
              << "       hm_app_cpp --monitor=logic [--fault=invalid_transition|unknown_state]" << std::endl;
}

}  // namespace

namespace hm_app
{

bool ExitRequested()
{
    return g_exit_requested;
}

bool TakeFaultRequest()
{
    return g_fault_requested.exchange(false);
}

void SleepUnlessExitRequested(const std::chrono::milliseconds duration)
{
    using Clock = std::chrono::steady_clock;

    const auto end{Clock::now() + duration};
    while (!ExitRequested() && (Clock::now() < end))
    {
        // sleep_for() resumes after a signal, so sleep in short slices.
        // They keep the reaction to SIGTERM well within `shutdown_timeout_ms` in config.json.
        std::this_thread::sleep_for(std::min<Clock::duration>(std::chrono::milliseconds{50}, end - Clock::now()));
    }
}

bool ReportRunning()
{
    score::mw::lifecycle::report_running();
    return WritePidToFile(".pid");
}

bool ReportExited()
{
    return WritePidToFile(".exited");
}

}  // namespace hm_app

int main(int argc, char** argv)
{
    std::signal(SIGUSR1, HandleSignal);
    std::signal(SIGTERM, HandleSignal);
    std::signal(SIGINT, HandleSignal);

    const auto args{ParseArgs(argc, argv)};
    std::optional<bool> succeeded{};
    if (args.has_value() && (args->monitor == std::string_view{"heartbeat"}))
    {
        const auto fault{ParseHeartbeatFault(args->fault)};
        if (fault.has_value())
        {
            succeeded = hm_app::RunHeartbeatScenario(fault.value());
        }
    }
    if (args.has_value() && (args->monitor == std::string_view{"deadline"}))
    {
        const auto fault{ParseDeadlineFault(args->fault)};
        if (fault.has_value())
        {
            succeeded = hm_app::RunDeadlineScenario(fault.value());
        }
    }
    if (args.has_value() && (args->monitor == std::string_view{"logic"}))
    {
        const auto fault{ParseLogicFault(args->fault)};
        if (fault.has_value())
        {
            succeeded = hm_app::RunLogicScenario(fault.value());
        }
    }

    if (!succeeded.has_value())
    {
        PrintUsage();
        return EXIT_FAILURE;
    }
    return succeeded.value() ? EXIT_SUCCESS : EXIT_FAILURE;
}
