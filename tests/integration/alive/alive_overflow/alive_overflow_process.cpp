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

#include <unistd.h>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>

#include "tests/integration/alive/alive_overflow/alive_overflow_files.hpp"
#include <score/mw/lifecycle/alive.h>
#include <score/mw/lifecycle/report_running.h>

namespace
{
using namespace std::chrono_literals;

/// @brief Time between two alive indications when reporting normally
constexpr auto kAlivePeriod = 50ms;
/// @brief Alive indications reported normally by the first start before flooding, so that its supervision is Ok
constexpr int kNormalReportsBeforeFlood = 20;
/// @brief Alive indications reported without delay to overflow the checkpoint ring buffer (capacity 512)
constexpr int kFloodReports = 4 * 512;
/// @brief Time a later start reports normally before it stops reporting on purpose
constexpr auto kSupervisedPeriod = 2s;

static_assert(std::atomic<int>::is_always_lock_free, "g_exit_requested is written from a signal handler");
std::atomic<int> g_exit_requested{0};

void sigtermHandler(int)
{
    g_exit_requested.store(1);
}

bool exitRequested()
{
    return g_exit_requested.load() != 0;
}

int readInt(const std::string& path)
{
    std::ifstream file{path};
    int value{0};
    if (file >> value)
    {
        return value;
    }
    return 0;
}

void writeValue(const std::string& path, const std::string& value)
{
    // Written to a temporary file and renamed, so that a reader never sees a partially written file
    const std::string tmp_path = path + ".tmp";
    {
        std::ofstream file{tmp_path};
        file << value;
    }
    std::filesystem::rename(tmp_path, path);
}

void reportPeriodicallyUntilTerminated(const score::mw::lifecycle::Alive& alive)
{
    while (!exitRequested())
    {
        alive.ReportAlive();
        std::this_thread::sleep_for(kAlivePeriod);
    }
}

void flood(const score::mw::lifecycle::Alive& alive)
{
    for (int i = 0; i < kFloodReports; ++i)
    {
        alive.ReportAlive();
    }
}

/// @brief Behaviour of a start that is expected to be supervised normally
/// @details Reports for kSupervisedPeriod, then stops reporting until it is terminated, which must fail its
/// supervision. Only the first instance to get there does so, later ones report until terminated.
int behaveSupervised(const score::mw::lifecycle::Alive& alive, const std::string& id, int start_count)
{
    const std::string stopped_path = stoppedReportingPath(id);
    if (std::filesystem::exists(stopped_path))
    {
        reportPeriodicallyUntilTerminated(alive);
        return EXIT_SUCCESS;
    }

    const auto end = std::chrono::steady_clock::now() + kSupervisedPeriod;
    while (!exitRequested() && (std::chrono::steady_clock::now() < end))
    {
        alive.ReportAlive();
        std::this_thread::sleep_for(kAlivePeriod);
    }

    std::cout << id << " start " << start_count << " stops reporting alive" << std::endl;
    writeValue(stopped_path, std::to_string(start_count) + " " + std::to_string(getpid()));
    while (!exitRequested())
    {
        std::this_thread::sleep_for(10ms);
    }
    return EXIT_SUCCESS;
}

void reportRunning(const score::mw::lifecycle::Alive& alive, const std::string& id, int start_count)
{
    score::mw::lifecycle::report_running();
    alive.ReportAlive();
    writeValue(reportingPath(id), std::to_string(start_count));
}
}  // namespace

/// Usage: alive_overflow_process <identifier> [mode]
///
/// Every start increments <identifier>_start_count, writes its pid to <identifier>.pid and, after reporting running
/// and a first alive indication, writes its start count to <identifier>_reporting.
///
/// Modes:
///  flood_once (default):  1st start reports normally, then overflows its checkpoint ring buffer once, then reports
///                         normally until terminated.
///  flood_until_killed:    1st start reports without delay forever and ignores SIGTERM.
///  flood_before_running:  every start overflows the ring buffer before reporting running.
///  flood_always:          every start reports running, then reports without delay until terminated.
///  flood_from_start:      every start reports from a separate thread without delay from process start; it reports
///                         running after the ring buffer overflowed, the flood never pauses.
///
/// Later starts (all starts for flood_before_running) report normally for 2s, write "<start count> <pid>" to
/// <identifier>_stopped_reporting and stop reporting until terminated, as long as that file does not exist yet.
/// Starts after that report normally until terminated.
int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "Usage: " << argv[0] << " <identifier> [mode]" << std::endl;
        return EXIT_FAILURE;
    }
    const std::string id{argv[1]};
    const std::string_view mode{(argc > 2) ? argv[2] : "flood_once"};

    const std::string start_count_path = startCountPath(id);
    const int start_count = readInt(start_count_path) + 1;
    writeValue(start_count_path, std::to_string(start_count));
    writeValue(pidPath(id), std::to_string(getpid()));
    std::cout << id << " start " << start_count << " pid " << getpid() << " mode " << mode << std::endl;

    if (std::signal(SIGTERM, sigtermHandler) == SIG_ERR)
    {
        std::cerr << "Failed to register SIGTERM handler" << std::endl;
        return EXIT_FAILURE;
    }

    score::mw::lifecycle::Alive alive{id};

    if (mode == "flood_always")
    {
        reportRunning(alive, id, start_count);
        while (!exitRequested())
        {
            alive.ReportAlive();
        }
        return EXIT_SUCCESS;
    }

    if (mode == "flood_from_start")
    {
        // All alive indications are reported by this one thread, the ring buffer has a single producer
        std::atomic<int> reports{0};
        std::thread flooding{[&alive, &reports]() {
            while (!exitRequested())
            {
                alive.ReportAlive();
                if (reports.load(std::memory_order_relaxed) < kFloodReports)
                {
                    reports.fetch_add(1, std::memory_order_relaxed);
                }
            }
        }};
        while (!exitRequested() && (reports.load(std::memory_order_relaxed) < kFloodReports))
        {
            std::this_thread::sleep_for(1ms);
        }
        score::mw::lifecycle::report_running();
        writeValue(reportingPath(id), std::to_string(start_count));
        flooding.join();
        return EXIT_SUCCESS;
    }

    if (mode == "flood_before_running")
    {
        flood(alive);
        reportRunning(alive, id, start_count);
        return behaveSupervised(alive, id, start_count);
    }

    if (start_count > 1)
    {
        reportRunning(alive, id, start_count);
        return behaveSupervised(alive, id, start_count);
    }

    if (mode == "flood_until_killed")
    {
        // Ignores SIGTERM, so that it is killed while reporting
        static_cast<void>(std::signal(SIGTERM, SIG_IGN));
        reportRunning(alive, id, start_count);
        for (int i = 0; i < kNormalReportsBeforeFlood; ++i)
        {
            alive.ReportAlive();
            std::this_thread::sleep_for(kAlivePeriod);
        }
        std::cout << id << " start " << start_count << " floods until killed" << std::endl;
        while (true)
        {
            alive.ReportAlive();
        }
    }

    if (mode != "flood_once")
    {
        std::cerr << "Unknown mode " << mode << std::endl;
        return EXIT_FAILURE;
    }

    reportRunning(alive, id, start_count);
    for (int i = 0; (i < kNormalReportsBeforeFlood) && !exitRequested(); ++i)
    {
        alive.ReportAlive();
        std::this_thread::sleep_for(kAlivePeriod);
    }
    std::cout << id << " start " << start_count << " floods" << std::endl;
    flood(alive);
    reportPeriodicallyUntilTerminated(alive);
    return EXIT_SUCCESS;
}
