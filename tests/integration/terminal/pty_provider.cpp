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

/// @file  pty_provider.cpp
/// @brief Provides the terminals for the terminal processes.
///
/// @details Creates a pseudo terminal and links its slave side to kPtyTerminal, creates the regular file
///          kFileTerminal and then reports kRunning, so the Launch Manager starts the terminal processes only
///          when both exist. Until it is terminated, it copies everything written to the pseudo terminal into
///          kPtyOutput, which test.py checks.
///
///          It keeps the slave side open, so the output stays readable after the terminal process has closed
///          the pseudo terminal. It opens the slave with O_NOCTTY and is not a session leader, so the pseudo
///          terminal has no controlling session until the terminal process opens it.

#include <gtest/gtest.h>

#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string_view>
#include <thread>

#include "tests/integration/terminal/common.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/report_running.h>

namespace
{
int g_master_fd{-1};
int g_slave_fd{-1};

/// @brief Appends everything the master side can read now to `output`.
void drainMaster(std::FILE* output)
{
    char buffer[256];
    for (;;)
    {
        const ssize_t count = ::read(g_master_fd, buffer, sizeof(buffer));
        if (count > 0)
        {
            static_cast<void>(std::fwrite(buffer, 1U, static_cast<std::size_t>(count), output));
            continue;
        }
        if ((count < 0) && (errno == EINTR))
        {
            continue;
        }
        // EAGAIN: nothing to read now. Other errors are not expected while the slave side is open.
        break;
    }
    static_cast<void>(std::fflush(output));
}
}  // namespace

TEST(PtyProvider, ProvidesTerminals)
{
    TEST_STEP("Remove the terminals of an earlier run")
    {
        // check_clean() does not see a dangling symbolic link, so remove the files directly.
        for (const std::string_view path : {kPtyTerminal, kFileTerminal, kPtyOutput})
        {
            ASSERT_TRUE((::unlink(path.data()) == 0) || (errno == ENOENT))
                << "unlink " << path << ": " << std::strerror(errno);
        }
    }

    TEST_STEP("Create a pseudo terminal")
    {
        g_master_fd = ::posix_openpt(O_RDWR | O_NOCTTY);
        ASSERT_GE(g_master_fd, 0) << "posix_openpt: " << std::strerror(errno);
        ASSERT_EQ(::grantpt(g_master_fd), 0) << "grantpt: " << std::strerror(errno);
        ASSERT_EQ(::unlockpt(g_master_fd), 0) << "unlockpt: " << std::strerror(errno);
        const char* const slave_name = ::ptsname(g_master_fd);
        ASSERT_NE(slave_name, nullptr) << "ptsname: " << std::strerror(errno);

        g_slave_fd = ::open(slave_name, O_RDWR | O_NOCTTY);
        ASSERT_GE(g_slave_fd, 0) << "open " << slave_name << ": " << std::strerror(errno);

        const int flags = ::fcntl(g_master_fd, F_GETFL);
        ASSERT_NE(flags, -1) << std::strerror(errno);
        ASSERT_EQ(::fcntl(g_master_fd, F_SETFL, flags | O_NONBLOCK), 0) << std::strerror(errno);

        ASSERT_EQ(::symlink(slave_name, kPtyTerminal.data()), 0)
            << "symlink " << kPtyTerminal << " -> " << slave_name << ": " << std::strerror(errno);
        std::cout << "Pseudo terminal " << slave_name << " linked to " << kPtyTerminal << std::endl;
    }

    TEST_STEP("Create a regular file to use as terminal")
    {
        ASSERT_TRUE(touch_file(kFileTerminal));
    }

    TEST_STEP("Report running")
    {
        score::mw::lifecycle::report_running();
    }
}

int main()
{
    // The terminal processes become session leaders of their own sessions, so a hangup of their terminal
    // does not reach this process. Ignore it anyway, so that the output is still copied if it does.
    static_cast<void>(std::signal(SIGHUP, SIG_IGN));

    TestRunner::Init();
    const int result = TestRunner::RunTests();

    std::FILE* const output = (g_master_fd >= 0) ? std::fopen(kPtyOutput.data(), "w") : nullptr;
    while (!TestRunner::g_exit_requested)
    {
        if (output != nullptr)
        {
            drainMaster(output);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    if (output != nullptr)
    {
        drainMaster(output);
        static_cast<void>(std::fclose(output));
    }
    if (g_slave_fd >= 0)
    {
        static_cast<void>(::close(g_slave_fd));
    }
    if (g_master_fd >= 0)
    {
        static_cast<void>(::close(g_master_fd));
    }
    return result;
}
