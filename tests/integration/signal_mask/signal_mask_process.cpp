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

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ostream>
#include <string>
#include <thread>
#include <vector>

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

/// @brief A thread of the Launch Manager, as listed in /proc/<pid>/task.
struct LaunchManagerThread
{
    /// @brief Thread id, the name of the thread's directory in /proc/<pid>/task.
    std::string id;
    /// @brief Thread name, from /proc/<pid>/task/<tid>/comm.
    std::string name;
    /// @brief Blocked signals, from the SigBlk line of /proc/<pid>/task/<tid>/status.
    std::uint64_t blocked_signals;
};

std::ostream& operator<<(std::ostream& outstream, const LaunchManagerThread& thread)
{
    return outstream << thread.id << " (" << thread.name << ")";
}

/// @return Whether the signal is blocked in the thread.
bool is_blocked(const LaunchManagerThread& thread, const int signal_number)
{
    // Bit n - 1 of the SigBlk mask stands for signal n.
    return (thread.blocked_signals & (std::uint64_t{1U} << static_cast<unsigned int>(signal_number - 1))) != 0U;
}

/// @brief Reads the name and the blocked signals of all threads of the process `pid`.
std::vector<LaunchManagerThread> read_threads(const std::string& pid)
{
    std::vector<LaunchManagerThread> threads;
    for (const auto& task : std::filesystem::directory_iterator{"/proc/" + pid + "/task"})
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

        std::string name;
        std::ifstream comm{task.path() / "comm"};
        std::getline(comm, name);
        threads.push_back({task.path().filename().string(), name, std::stoull(blocked_hex, nullptr, 16)});
    }
    return threads;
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

TEST(SignalMask, LaunchManagerThreadsBlockTheSignals)
{
#if defined(__QNX__)
    GTEST_SKIP() << "The signal masks of the threads are read from /proc/<pid>/task, which only exists on Linux";
#else
    // Then the Launch Manager threads block the signals, so that only the signal handler thread receives SIGTERM and
    // SIGINT and the other signals have no effect:
    const std::string launch_manager_pid = std::to_string(getppid());
    std::vector<LaunchManagerThread> threads;

    TEST_STEP("Read the signal masks of the Launch Manager threads")
    {
        threads = read_threads(launch_manager_pid);
        ASSERT_GT(threads.size(), 1U) << "Expected the Launch Manager to run several threads";
    }

    TEST_STEP("Check that exactly one thread is the signal handler thread")
    {
        const auto signal_handler_threads =
            std::count_if(threads.begin(), threads.end(), [](const LaunchManagerThread& thread) {
                return thread.name == kSignalHandlerThreadName;
            });
        EXPECT_EQ(signal_handler_threads, 1) << "Expected exactly one thread named " << kSignalHandlerThreadName;
    }

    TEST_STEP("Check that the main thread does not block the fault signals")
    {
        // Only the main thread is checked, sanitizer runtimes start their own threads with all signals blocked.
        for (const auto& thread : threads)
        {
            if (thread.id != launch_manager_pid)
            {
                continue;
            }
            for (const int fault_signal : {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGTRAP})
            {
                EXPECT_FALSE(is_blocked(thread, fault_signal))
                    << "Signal " << fault_signal << " is blocked in thread " << thread;
            }
        }
    }

    TEST_STEP("Check that every thread blocks the signals that the Launch Manager does not handle")
    {
        for (const auto& thread : threads)
        {
            for (const int not_handled : {SIGHUP, SIGQUIT, SIGUSR1, SIGUSR2, SIGPIPE, SIGALRM})
            {
                EXPECT_TRUE(is_blocked(thread, not_handled))
                    << "Signal " << not_handled << " is not blocked in thread " << thread;
            }
        }
    }

    TEST_STEP("Check that every thread except the signal handler thread blocks SIGTERM and SIGINT")
    {
        for (const auto& thread : threads)
        {
            if (thread.name == kSignalHandlerThreadName)
            {
                // While waiting in sigwait(), the kernel unblocks the awaited signals for this thread.
                continue;
            }
            for (const int shutdown_signal : {SIGTERM, SIGINT})
            {
                EXPECT_TRUE(is_blocked(thread, shutdown_signal))
                    << "Signal " << shutdown_signal << " is not blocked in thread " << thread;
            }
        }
    }
#endif
}

TEST(SignalMask, LaunchManagerIgnoresSignalsItDoesNotHandle)
{
    const pid_t launch_manager_pid = getppid();

    TEST_STEP("Send SIGUSR2 to the Launch Manager")
    {
        ASSERT_EQ(kill(launch_manager_pid, SIGUSR2), 0);
    }

    TEST_STEP("Check that the Launch Manager is still running")
    {
        std::this_thread::sleep_for(std::chrono::milliseconds{500});
        // A terminated Launch Manager would no longer be the parent of this process.
        EXPECT_EQ(getppid(), launch_manager_pid) << "The Launch Manager terminated on SIGUSR2";
    }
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
