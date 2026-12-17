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
#ifndef TESTS_INTEGRATION_QNX_DAEMON_MONITORING_DAEMON_UTILS_HPP
#define TESTS_INTEGRATION_QNX_DAEMON_MONITORING_DAEMON_UTILS_HPP

#include <sys/procmgr.h>
#include <sys/types.h>
#include <unistd.h>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>

/// @brief File in which the daemon component stores its pid after it called procmgr_daemon(). Its creation signals
/// that the daemon is ready: the configurations use it as the file of a file_state ready condition (with the
/// absolute path in the bin_dir). The daemon and the control client share a working directory, the bin_dir.
constexpr std::string_view daemon_pid_file = "daemon.pid";

/// @brief File created by the control client to make a crashing daemon component crash.
constexpr std::string_view daemon_crash_trigger_file = "daemon_crash_trigger";

/// @brief Detaches the calling process from the Launch Manager with procmgr_daemon(), like a QNX daemon does.
/// @details procmgr_daemon() leaves an "exited" wait record with status EXIT_SUCCESS for the Launch Manager while
/// the process keeps running with the same pid.
///  - PROCMGR_DAEMON_NOCHDIR keeps the working directory shared with the control client.
///  - PROCMGR_DAEMON_NODEVNULL keeps stdout/stderr for the test output.
/// @return True on success.
inline bool daemonize()
{
    return procmgr_daemon(EXIT_SUCCESS, PROCMGR_DAEMON_NOCHDIR | PROCMGR_DAEMON_NODEVNULL) != -1;
}

/// @brief Stores the pid of the calling process in @p path. Writes a temporary file and renames it, so a reader
/// never sees a partially written pid.
/// @return True on success.
inline bool write_pid_file(const std::string_view path)
{
    const std::string final_path{path};
    const std::string tmp_path = final_path + ".tmp";
    {
        std::ofstream file{tmp_path};
        file << getpid();
        if (!file.good())
        {
            return false;
        }
    }
    return std::rename(tmp_path.c_str(), final_path.c_str()) == 0;
}

/// @return The pid stored in @p path, or -1 if it could not be read.
inline pid_t read_pid_file(const std::string_view path)
{
    std::ifstream file{std::string{path}};
    long pid = -1;
    if (!(file >> pid))
    {
        return -1;
    }
    return static_cast<pid_t>(pid);
}

/// @return True if a process with @p pid exists.
inline bool process_exists(const pid_t pid)
{
    return (kill(pid, 0) == 0) || (errno != ESRCH);
}

/// @brief Waits until no process with @p pid exists anymore. A terminated process that has not been reaped by its
/// parent still exists, so this also verifies that the Launch Manager reaped the process.
/// @return True if the process is gone within @p timeout.
inline bool wait_until_process_gone(const pid_t pid, const std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (process_exists(pid))
    {
        if (std::chrono::steady_clock::now() >= deadline)
        {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return true;
}

#endif  // TESTS_INTEGRATION_QNX_DAEMON_MONITORING_DAEMON_UTILS_HPP
