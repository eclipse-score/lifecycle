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

#include <cstdlib>
#include <optional>
#include <string_view>
#include <vector>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include "score/mw/launch_manager/osal/ipc_comms.hpp"

namespace score::mw::lifecycle::internal
{
// Defined in run.cpp. Not part of run.hpp because it is internal to the daemon.
void reserveFD(int fd);
std::optional<int> parseArguments(
    int argc,
    const char* argv[],
    std::string_view& config_path,
    std::optional<std::string_view>& mw_com_config_path,
    std::vector<const char*>& watchdog_args);
}  // namespace score::mw::lifecycle::internal

using score::mw::lifecycle::internal::parseArguments;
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

class parse_arguments_test : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "interface-test");
        RecordProperty("DerivationTechnique", "equivalence-classes");
    }

    /// @return The result of parseArguments() for the command line `args`, which starts with the program name.
    std::optional<int> parse(std::vector<const char*> args)
    {
        return parseArguments(
            static_cast<int>(args.size()), args.data(), config_path_, mw_com_config_path_, watchdog_args_);
    }

    std::string_view config_path_{"default.bin"};
    std::optional<std::string_view> mw_com_config_path_;
    std::vector<const char*> watchdog_args_;
};

TEST_F(parse_arguments_test, parse_arguments_test_service_instance_manifest)
{
    RecordProperty(
        "Description",
        "This test verifies that --service_instance_manifest sets the path to the mw::com configuration.");

    EXPECT_EQ(parse({"launch_manager", "--service_instance_manifest", "/opt/mw_com_config.json"}), std::nullopt);
    EXPECT_EQ(mw_com_config_path_, "/opt/mw_com_config.json");
}

TEST_F(parse_arguments_test, parse_arguments_test_no_service_instance_manifest)
{
    RecordProperty(
        "Description",
        "This test verifies that the path to the mw::com configuration is not set without "
        "--service_instance_manifest.");

    EXPECT_EQ(parse({"launch_manager", "-c", "config.bin"}), std::nullopt);
    EXPECT_EQ(mw_com_config_path_, std::nullopt);
}

TEST_F(parse_arguments_test, parse_arguments_test_service_instance_manifest_without_value)
{
    RecordProperty(
        "Description",
        "This test verifies that --service_instance_manifest at the end of the arguments fails with the usage "
        "message.");

    testing::internal::CaptureStderr();
    EXPECT_EQ(parse({"launch_manager", "--service_instance_manifest"}), EXIT_FAILURE);
    EXPECT_THAT(testing::internal::GetCapturedStderr(), testing::StartsWith("Usage:"));
}

TEST_F(parse_arguments_test, parse_arguments_test_service_instance_manifest_before_separator)
{
    RecordProperty(
        "Description",
        "This test verifies that --service_instance_manifest followed by -- fails with the usage message and does not "
        "take -- as its value.");

    testing::internal::CaptureStderr();
    EXPECT_EQ(parse({"launch_manager", "--service_instance_manifest", "--", "watchdog_option"}), EXIT_FAILURE);
    EXPECT_THAT(testing::internal::GetCapturedStderr(), testing::StartsWith("Usage:"));
    EXPECT_EQ(mw_com_config_path_, std::nullopt);
}

TEST_F(parse_arguments_test, parse_arguments_test_service_instance_manifest_after_separator)
{
    RecordProperty(
        "Description",
        "This test verifies that --service_instance_manifest after -- is passed to the watchdog implementation.");

    EXPECT_EQ(parse({"launch_manager", "--", "--service_instance_manifest", "/opt/mw_com_config.json"}), std::nullopt);
    EXPECT_EQ(mw_com_config_path_, std::nullopt);
    EXPECT_THAT(
        watchdog_args_,
        testing::ElementsAre(testing::StrEq("--service_instance_manifest"), testing::StrEq("/opt/mw_com_config.json")));
}

TEST_F(parse_arguments_test, parse_arguments_test_help_lists_service_instance_manifest)
{
    RecordProperty("Description", "This test verifies that -h lists --service_instance_manifest.");

    testing::internal::CaptureStdout();
    EXPECT_EQ(parse({"launch_manager", "-h"}), EXIT_SUCCESS);
    EXPECT_THAT(testing::internal::GetCapturedStdout(), testing::HasSubstr("--service_instance_manifest"));
}
