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

/// @file  terminal_process.cpp
/// @brief Checks the process state that the "terminal" sandbox option sets up.
///
/// @details Arguments:
///          --expect-tty  The terminal is the pseudo terminal kPtyTerminal, which must become the controlling
///                        terminal. Without it, the terminal is the regular file kFileTerminal.
///
///          Two binaries are built from this source. The GTest XML result file name is derived from the
///          executable name, so their results do not collide.

#include <gtest/gtest.h>

#include <fcntl.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>
#include <iostream>
#include <string>
#include <string_view>

#include "tests/integration/terminal/common.hpp"
#include "tests/utils/test_helper/test_runner.hpp"

namespace
{
std::string g_terminal;
bool g_expect_tty{false};

constexpr int kStandardFds[] = {STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO};

bool isSameFile(const struct stat& lhs, const struct stat& rhs)
{
    return (lhs.st_dev == rhs.st_dev) && (lhs.st_ino == rhs.st_ino);
}
}  // namespace

TEST(Terminal, ProcessIsSessionLeader)
{
    EXPECT_EQ(::getsid(0), ::getpid()) << "The process does not lead its own session";
    EXPECT_EQ(::getpgid(0), ::getpid()) << "The process does not lead its own process group";
}

TEST(Terminal, StandardFdsReferToTerminal)
{
    struct stat terminal{};
    ASSERT_EQ(::stat(g_terminal.c_str(), &terminal), 0) << g_terminal << ": " << std::strerror(errno);

    for (const int fd : kStandardFds)
    {
        struct stat file{};
        ASSERT_EQ(::fstat(fd, &file), 0) << "fd " << fd << ": " << std::strerror(errno);
        EXPECT_TRUE(isSameFile(file, terminal)) << "fd " << fd << " does not refer to " << g_terminal;

        const int flags = ::fcntl(fd, F_GETFL);
        ASSERT_NE(flags, -1) << "fd " << fd << ": " << std::strerror(errno);
        EXPECT_EQ(flags & O_ACCMODE, O_RDWR) << "fd " << fd << " is not open for reading and writing";
    }
}

TEST(Terminal, NoOtherFdRefersToTerminal)
{
    struct stat terminal{};
    ASSERT_EQ(::stat(g_terminal.c_str(), &terminal), 0) << g_terminal << ": " << std::strerror(errno);

    const long max_fd = ::sysconf(_SC_OPEN_MAX);
    ASSERT_GT(max_fd, 0);
    for (int fd = STDERR_FILENO + 1; fd < max_fd; ++fd)
    {
        struct stat file{};
        if (::fstat(fd, &file) == 0)
        {
            EXPECT_FALSE(isSameFile(file, terminal)) << "fd " << fd << " also refers to " << g_terminal;
        }
    }
}

TEST(Terminal, TerminalIsControllingTerminal)
{
    if (!g_expect_tty)
    {
        for (const int fd : kStandardFds)
        {
            EXPECT_EQ(::isatty(fd), 0) << "fd " << fd << " is a terminal device";
        }
        EXPECT_EQ(::tcgetsid(STDIN_FILENO), -1) << "A regular file has a session";
        return;
    }

    for (const int fd : kStandardFds)
    {
        EXPECT_EQ(::isatty(fd), 1) << "fd " << fd << " is not a terminal device: " << std::strerror(errno);
    }
    EXPECT_EQ(::tcgetsid(STDIN_FILENO), ::getsid(0))
        << "The terminal is not the controlling terminal of the session: " << std::strerror(errno);
    EXPECT_EQ(::tcgetpgrp(STDIN_FILENO), ::getpgid(0))
        << "The process group is not the foreground process group of the terminal: " << std::strerror(errno);
}

TEST(Terminal, OutputReachesTerminal)
{
    std::cout << kStdoutMarker << std::endl;
    std::cerr << kStderrMarker << std::endl;
    EXPECT_TRUE(std::cout.good());
    EXPECT_TRUE(std::cerr.good());
}

int main(int argc, char** argv)
{
    for (int i = 1; i < argc; ++i)
    {
        const std::string_view arg{argv[i]};
        if (arg == "--expect-tty")
        {
            g_expect_tty = true;
        }
        else
        {
            std::cerr << "Unknown argument '" << arg << "', expected --expect-tty" << std::endl;
            return 1;
        }
    }
    g_terminal = std::string{g_expect_tty ? kPtyTerminal : kFileTerminal};

    const char* const executable_path = (argc > 0) ? *argv : __FILE__;
    TestRunner::Init(executable_path);
    return TestRunner::RunTests();
}
