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
#include <pthread.h>
#include <unistd.h>

#include <csignal>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

#include <gtest/gtest.h>

#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/report_running.h>

namespace
{

/// @brief Created after the Launch Manager stopped this process with SIGTERM.
constexpr const char* kSigtermReceivedFile = "sigterm_received";

#if !defined(__QNX__)
/// @brief Name of the signal handler thread of the Launch Manager.
constexpr const char* kSignalHandlerThreadName = "lm_signal";

/// @brief Name of the thread of the Launch Manager that waits for SIGCHLD.
constexpr const char* kOsHandlerThreadName = "os_handler";

/// @return Bit of the signal in a SigBlk mask of /proc/<pid>/task/<tid>/status.
std::uint64_t bitOf(const int signal_number)
{
    return std::uint64_t{1U} << static_cast<unsigned int>(signal_number - 1);
}
#endif

}  // namespace

// Given a configuration with one component, this process.
// When the Launch Manager starts it:

TEST(SignalMask, LaunchedProcessHasNoBlockedSignals)
{
    TEST_STEP("Check the signal mask of this process")
    {
        sigset_t blocked{};
        ASSERT_EQ(pthread_sigmask(SIG_BLOCK, nullptr, &blocked), 0);
        // sigismember() returns -1 for numbers that are not valid signals.
        for (int signal_number = 1; signal_number <= SIGRTMAX; ++signal_number)
        {
            EXPECT_NE(sigismember(&blocked, signal_number), 1) << "Signal " << signal_number << " is blocked";
        }
    }

    TEST_STEP("Report running")
    {
        score::mw::lifecycle::report_running();
    }
}

TEST(SignalMask, LaunchManagerThreadsBlockTheHandledSignals)
{
#if defined(__QNX__)
    GTEST_SKIP() << "The signal masks of the threads are read from /proc/<pid>/task, which only exists on Linux";
#else
    const std::string launch_manager_pid = std::to_string(getppid());
    const std::filesystem::path tasks{"/proc/" + launch_manager_pid + "/task"};
    std::size_t threads{0U};
    std::size_t signal_handler_threads{0U};

    for (const auto& task : std::filesystem::directory_iterator{tasks})
    {
        std::ifstream status{task.path() / "status"};
        std::string line;
        std::string blocked_hex;
        while (std::getline(status, line))
        {
            if (line.rfind("SigBlk:", 0U) == 0U)
            {
                blocked_hex = line.substr(std::string{"SigBlk:"}.size());
            }
        }
        if (blocked_hex.empty())
        {
            // The thread has ended in the meantime.
            continue;
        }
        ++threads;

        std::string name;
        std::ifstream comm{task.path() / "comm"};
        std::getline(comm, name);
        if (name == kSignalHandlerThreadName)
        {
            ++signal_handler_threads;
        }

        const std::uint64_t blocked = std::stoull(blocked_hex, nullptr, 16);
        const std::string thread = task.path().filename().string() + " (" + name + ")";
        if (task.path().filename() == launch_manager_pid)
        {
            // Checked in the main thread only, sanitizer runtimes start their own threads with all signals blocked.
            EXPECT_EQ(blocked & bitOf(SIGSEGV), 0U) << "SIGSEGV is blocked in the main thread";
        }
        if (name == kSignalHandlerThreadName)
        {
            // While waiting in sigwait(), the kernel unblocks the awaited signals for this thread.
            continue;
        }
        EXPECT_NE(blocked & bitOf(SIGTERM), 0U) << "SIGTERM is not blocked in thread " << thread;
        EXPECT_NE(blocked & bitOf(SIGINT), 0U) << "SIGINT is not blocked in thread " << thread;
        if (name != kOsHandlerThreadName)
        {
            // While waiting in sigwait(), the kernel unblocks SIGCHLD for the OsHandler thread.
            EXPECT_NE(blocked & bitOf(SIGCHLD), 0U) << "SIGCHLD is not blocked in thread " << thread;
        }
    }

    EXPECT_GT(threads, 1U) << "Expected the Launch Manager to run several threads";
    EXPECT_EQ(signal_handler_threads, 1U) << "Expected exactly one thread named " << kSignalHandlerThreadName;
#endif
}

int main()
{
    TestRunner::Init();
    const auto result = TestRunner::RunTests();
    TestRunner::EndTest();
    // The Launch Manager stops this process with SIGTERM as part of its shutdown.
    TestRunner::WaitForTermination();
    std::ofstream sigterm_received{kSigtermReceivedFile};
    return result;
}
