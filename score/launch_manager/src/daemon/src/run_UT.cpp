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
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <gtest/gtest.h>

#include "score/mw/launch_manager/osal/ipc_comms.hpp"

namespace score::mw::lifecycle::internal
{
// Defined in run.cpp. Not part of run.hpp because it is internal to the daemon.
void reserveFD(int fd);
}  // namespace score::mw::lifecycle::internal

using score::mw::lifecycle::internal::reserveFD;
using score::mw::lifecycle::internal::osal::IpcCommsSync;

class reserve_fd_test : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "interface-test");
        RecordProperty("DerivationTechnique", "explorative-testing");
        ::close(kFd);
    }

    void TearDown() override
    {
        ::close(kFd);
    }

    static constexpr int kFd = IpcCommsSync::sync_fd;
};

TEST_F(reserve_fd_test, reserve_fd_test_closed_fd)
{
    RecordProperty(
        "Description", "This test verifies that reserveFD points a closed fd to /dev/null and sets FD_CLOEXEC on it.");

    reserveFD(kFd);

    const int flags = ::fcntl(kFd, F_GETFD);
    ASSERT_NE(flags, -1);
    EXPECT_NE(flags & FD_CLOEXEC, 0);

    struct stat fd_stat{};
    struct stat dev_null_stat{};
    ASSERT_EQ(::fstat(kFd, &fd_stat), 0);
    ASSERT_EQ(::stat("/dev/null", &dev_null_stat), 0);
    EXPECT_EQ(fd_stat.st_rdev, dev_null_stat.st_rdev);
}

TEST_F(reserve_fd_test, reserve_fd_test_inherited_fd)
{
    RecordProperty(
        "Description",
        "This test verifies that reserveFD aborts if the fd is already open without FD_CLOEXEC, "
        "as when it is inherited from the parent process.");

    int pipe_fds[2];
    ASSERT_EQ(::pipe(pipe_fds), 0);
    ASSERT_EQ(::dup2(pipe_fds[0], kFd), kFd);
    if (pipe_fds[0] != kFd)
    {
        ::close(pipe_fds[0]);
    }
    if (pipe_fds[1] != kFd)
    {
        ::close(pipe_fds[1]);
    }

    EXPECT_DEATH(reserveFD(kFd), "file descriptor already in use");
}

TEST_F(reserve_fd_test, reserve_fd_test_open_cloexec_fd)
{
    RecordProperty(
        "Description", "This test verifies that reserveFD aborts if the fd is already open with FD_CLOEXEC.");

    int pipe_fds[2];
    ASSERT_EQ(::pipe(pipe_fds), 0);
    ASSERT_EQ(::dup2(pipe_fds[0], kFd), kFd);
    ASSERT_EQ(::fcntl(kFd, F_SETFD, FD_CLOEXEC), 0);
    ::close(pipe_fds[0]);
    ::close(pipe_fds[1]);

    EXPECT_DEATH(reserveFD(kFd), "file descriptor already in use");
}
