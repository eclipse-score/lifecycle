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
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "score/mw/launch_manager/osal/start_process.hpp"
#include "tests/utils/mocks/mock_syscalls.hpp"

using namespace testing;

using namespace score::mw::lifecycle::internal::osal;
using namespace score::mw::lifecycle::internal;

namespace
{

// The sysexit mock can throw this to interrupt execution
struct SysExitException
{
};

/// @brief A successful execve() replaces the process image and never returns to its caller.
/// We mock this by throwing an exception to interrupt execution.
struct ExecveSuccess
{
};

// Define a matcher that checks a null-terminated char** against a vector of strings
MATCHER_P(ArgvMatches, expected_args, "")
{
    for (size_t i = 0; i < expected_args.size(); ++i)
    {
        // Check if the argument is null prematurely, or if the string doesn't match
        if (arg[i] == nullptr || std::string(arg[i]) != expected_args[i])
        {
            *result_listener << "mismatch at index " << i << " (expected: \"" << expected_args[i] << "\", got: \""
                             << (arg[i] ? arg[i] : "NULL") << "\")";
            return false;
        }
    }
    // execve argv must be null-terminated; ensure the last expected element is followed by NULL
    return arg[expected_args.size()] == nullptr;
}

MATCHER_P(CArrayMatches, expected, "")
{
    for (size_t i = 0; i < expected.size(); ++i)
    {
        if (arg[i] != expected[i])
        {
            *result_listener << "mismatch at index " << i << " (expected: " << expected[i] << ", got: " << arg[i]
                             << ")";
            return false;
        }
    }
    return true;
}

}  // namespace

class StartProcessTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "interface-test");
        RecordProperty("DerivationTechnique", "equivalence-classes");

        g_syscall_mock = std::make_unique<SyscallMock>();

        // Used by logging framework
        ON_CALL(*g_syscall_mock, access).WillByDefault(Invoke(__real_access));
        ON_CALL(*g_syscall_mock, fcntl).WillByDefault(Invoke(__real_fcntl));
        EXPECT_CALL(*g_syscall_mock, access).Times(AnyNumber());
        EXPECT_CALL(*g_syscall_mock, fcntl).Times(AnyNumber());

        ON_CALL(*g_syscall_mock, execve).WillByDefault(Throw(ExecveSuccess{}));

        EXPECT_CALL(*g_syscall_mock, getpid).Times(AnyNumber()).WillRepeatedly(Return(forked_pid_));

        config_.name = "TestComponent";
        config_.component_properties.application_profile.application_type = configuration::ApplicationType::Native;
        config_.deployment_config.process_command = configuration::ProcessCommand{"/bin/TestProcess", {}};
        config_.deployment_config.working_dir = "/tmp";
        config_.deployment_config.sandbox.security_policy = std::nullopt;
        config_.deployment_config.sandbox.scheduling_priority = 1;
        config_.deployment_config.sandbox.scheduling_policy = SCHED_RR;
        config_.deployment_config.sandbox.gid = 1;
        config_.deployment_config.sandbox.uid = 1;
        config_.deployment_config.sandbox.supplementary_group_ids = {};
    }

    void TearDown() override
    {
        comms_.reset();
        g_syscall_mock.reset();
    }

    void ExpectChildProcessStarts()
    {
        EXPECT_CALL(*g_syscall_mock, fork).WillOnce(Return(0));
    }

    void ExpectSuccessfulSchedulingAndSecurity()
    {
        EXPECT_CALL(*g_syscall_mock, setpgid).Times(AnyNumber()).WillRepeatedly(Return(0));
        EXPECT_CALL(*g_syscall_mock, sched_setscheduler).Times(AnyNumber()).WillRepeatedly(Return(0));
        EXPECT_CALL(*g_syscall_mock, setgid).Times(AnyNumber()).WillRepeatedly(Return(0));
        EXPECT_CALL(*g_syscall_mock, setuid).Times(AnyNumber()).WillRepeatedly(Return(0));
        EXPECT_CALL(*g_syscall_mock, setgroups).Times(AnyNumber()).WillRepeatedly(Return(0));
    }

    void ExpectSuccessfulChdir()
    {
        EXPECT_CALL(*g_syscall_mock, chdir).Times(AnyNumber()).WillRepeatedly(Return(0));
    }

    /// @brief Provides a comms block backed by a local buffer, as handed over by the ProcessLauncher for
    /// communicating processes.
    void UseComms()
    {
        std::memset(comms_buffer_.data(), 0, comms_buffer_.size());
        comms_ = IpcCommsP{reinterpret_cast<IpcCommsSync*>(comms_buffer_.data()), [](IpcCommsSync*) {
                           }};
    }

    OsalReturnType StartProcess()
    {
        return startProcess(pid_, config_, comms_ ? kCommsFd : -1, comms_);
    }

    static constexpr int kCommsFd = 123;
    const pid_t forked_pid_ = 23;

    configuration::ComponentConfig config_ = {};
    ProcessID pid_ = -1;
    IpcCommsP comms_;

    alignas(IpcCommsSync) std::array<std::byte, sizeof(IpcCommsSync)> comms_buffer_;
};

TEST_F(StartProcessTest, startProcessForkFailed)
{
    RecordProperty("Description", "Test that startProcess returns a failure if fork fails");

    EXPECT_CALL(*g_syscall_mock, fork).WillOnce(Return(-1));
    EXPECT_CALL(*g_syscall_mock, execve).Times(0);

    EXPECT_EQ(StartProcess(), OsalReturnType::kFail);
}

TEST_F(StartProcessTest, startProcessParentSuccess)
{
    RecordProperty(
        "Description", "Test that startProcess returns success and the pid of the child in the parent process");

    EXPECT_CALL(*g_syscall_mock, fork).WillOnce(Return(forked_pid_));
    EXPECT_CALL(*g_syscall_mock, execve).Times(0);
    EXPECT_CALL(*g_syscall_mock, sysexit).Times(0);

    EXPECT_EQ(StartProcess(), OsalReturnType::kSuccess);
    EXPECT_EQ(pid_, forked_pid_);
}

TEST_F(StartProcessTest, handleCommsFailsFnctl)
{
    RecordProperty(
        "Description", "Verify that the forked process exits if setting up comms fails due to a syscall failure");

    UseComms();
    ExpectChildProcessStarts();
    EXPECT_CALL(*g_syscall_mock, dup2(kCommsFd, IpcCommsSync::sync_fd)).WillOnce(Return(IpcCommsSync::sync_fd));
    EXPECT_CALL(*g_syscall_mock, fcntl).WillOnce(Return(-1));

    EXPECT_CALL(*g_syscall_mock, sysexit(EXIT_FAILURE)).WillOnce(Throw(SysExitException{}));

    EXPECT_THROW(static_cast<void>(StartProcess()), SysExitException);
}

TEST_F(StartProcessTest, handleCommsFailsDup2)
{
    RecordProperty(
        "Description", "Verify that the forked process exits if duplicating the comms fd fails during comms setup");

    UseComms();
    ExpectChildProcessStarts();
    EXPECT_CALL(*g_syscall_mock, dup2(kCommsFd, IpcCommsSync::sync_fd)).WillOnce(SetErrnoAndReturn(EBADF, -1));

    EXPECT_CALL(*g_syscall_mock, sysexit(EXIT_FAILURE)).WillOnce(Throw(SysExitException{}));

    EXPECT_THROW(static_cast<void>(StartProcess()), SysExitException);
}

TEST_F(StartProcessTest, handleCommsRetriesDup2OnEintr)
{
    RecordProperty(
        "Description", "Verify that dup2 is retried when interrupted by a signal (EINTR) while setting up comms");

    UseComms();
    ExpectChildProcessStarts();
    EXPECT_CALL(*g_syscall_mock, dup2(kCommsFd, IpcCommsSync::sync_fd))
        .WillOnce(SetErrnoAndReturn(EINTR, -1))
        .WillOnce(Return(IpcCommsSync::sync_fd));
    // Reaching fcntl proves the EINTR retry succeeded; fail it to end the flow deterministically.
    EXPECT_CALL(*g_syscall_mock, fcntl).WillOnce(Return(-1));

    EXPECT_CALL(*g_syscall_mock, sysexit(EXIT_FAILURE)).WillOnce(Throw(SysExitException{}));

    EXPECT_THROW(static_cast<void>(StartProcess()), SysExitException);
}

class SetSchedulingAndSecurityTest : public StartProcessTest
{
  protected:
    void SetUp() override
    {
        StartProcessTest::SetUp();

        ExpectChildProcessStarts();
        ExpectSuccessfulChdir();
        EXPECT_CALL(*g_syscall_mock, execve).Times(AtMost(1));
    }
};

TEST_F(SetSchedulingAndSecurityTest, setpgidFails)
{
    RecordProperty("Description", "Verify that the forked process exits if setting pgid fails");

    EXPECT_CALL(*g_syscall_mock, setpgid).WillOnce(Return(-1));
    EXPECT_CALL(*g_syscall_mock, sched_setscheduler).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setgid).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setuid).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setgroups).WillOnce(Return(0));

    EXPECT_CALL(*g_syscall_mock, sysexit(EXIT_FAILURE)).WillOnce(Throw(SysExitException{}));

    EXPECT_THROW(static_cast<void>(StartProcess()), SysExitException);
}

TEST_F(SetSchedulingAndSecurityTest, setgidFails)
{
    RecordProperty("Description", "Verify that the forked process exits if setting gid fails");

    EXPECT_CALL(*g_syscall_mock, setpgid).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, sched_setscheduler).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setgid).WillOnce(Return(-1));
    EXPECT_CALL(*g_syscall_mock, setuid).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setgroups).WillOnce(Return(0));

    EXPECT_CALL(*g_syscall_mock, sysexit(EXIT_FAILURE)).WillOnce(Throw(SysExitException{}));

    EXPECT_THROW(static_cast<void>(StartProcess()), SysExitException);
}

TEST_F(SetSchedulingAndSecurityTest, setuidFails)
{
    RecordProperty("Description", "Verify that the forked process exits if setting uid fails");

    EXPECT_CALL(*g_syscall_mock, setpgid).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, sched_setscheduler).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setgid).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setuid).WillOnce(Return(-1));
    EXPECT_CALL(*g_syscall_mock, setgroups).WillOnce(Return(0));

    EXPECT_CALL(*g_syscall_mock, sysexit(EXIT_FAILURE)).WillOnce(Throw(SysExitException{}));

    EXPECT_THROW(static_cast<void>(StartProcess()), SysExitException);
}

TEST_F(SetSchedulingAndSecurityTest, setschedFails)
{
    RecordProperty("Description", "Verify that the forked process exits if setting the scheduler fails");

    EXPECT_CALL(*g_syscall_mock, setpgid).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, sched_setscheduler).WillOnce(Return(-1));
    EXPECT_CALL(*g_syscall_mock, setgid).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setuid).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setgroups).WillOnce(Return(0));

    EXPECT_CALL(*g_syscall_mock, sysexit(EXIT_FAILURE)).WillOnce(Throw(SysExitException{}));

    EXPECT_THROW(static_cast<void>(StartProcess()), SysExitException);
}

TEST_F(SetSchedulingAndSecurityTest, setgroupsFails)
{
    RecordProperty("Description", "Verify that if setting supplementary gids fails, the forked process exits");

    config_.deployment_config.sandbox.supplementary_group_ids = {1, 2, 3};

    EXPECT_CALL(*g_syscall_mock, setpgid).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setgid).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setuid).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, sched_setscheduler).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setgroups).WillOnce(Return(-1));

    EXPECT_CALL(*g_syscall_mock, sysexit(EXIT_FAILURE)).WillOnce(Throw(SysExitException{}));

    EXPECT_THROW(static_cast<void>(StartProcess()), SysExitException);
}

TEST_F(SetSchedulingAndSecurityTest, setaffinityFails)
{
    RecordProperty("Description", "Verify that the forked process exits if setting the CPU affinity fails");

    config_.deployment_config.sandbox.affinity_mask = 0x1U;

    EXPECT_CALL(*g_syscall_mock, setpgid).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, sched_setscheduler).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setaffinity(0x1U)).WillOnce(SetErrnoAndReturn(EINVAL, -1));
    EXPECT_CALL(*g_syscall_mock, setgid).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setuid).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setgroups).WillOnce(Return(0));

    EXPECT_CALL(*g_syscall_mock, sysexit(EXIT_FAILURE)).WillOnce(Throw(SysExitException{}));

    EXPECT_THROW(static_cast<void>(StartProcess()), SysExitException);
}

TEST_F(SetSchedulingAndSecurityTest, setaffinityIgnore)
{
    RecordProperty("Description", "Verify that the CPU affinity is not changed if no affinity mask is configured");

    config_.deployment_config.sandbox.affinity_mask = std::nullopt;

    EXPECT_CALL(*g_syscall_mock, setpgid).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, sched_setscheduler).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setgid).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setuid).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setaffinity).Times(0);
    EXPECT_CALL(*g_syscall_mock, setgroups).WillOnce(Return(0));

    EXPECT_THROW(static_cast<void>(StartProcess()), ExecveSuccess);
}

TEST_F(SetSchedulingAndSecurityTest, umaskIsApplied)
{
    RecordProperty("Description", "Verify that the configured umask is set for the forked process");

    config_.deployment_config.sandbox.umask = 23U;  // 027 in octal

    ExpectSuccessfulSchedulingAndSecurity();

    // The forked process is simulated in the test process, so the umask of the test process is checked
    const mode_t original_umask = umask(0U);
    EXPECT_THROW(static_cast<void>(StartProcess()), ExecveSuccess);
    EXPECT_EQ(umask(original_umask), 23U);
}

TEST_F(SetSchedulingAndSecurityTest, umaskIsNotChangedWhenNotConfigured)
{
    RecordProperty("Description", "Verify that the umask is not changed if no umask is configured");

    config_.deployment_config.sandbox.umask = std::nullopt;

    ExpectSuccessfulSchedulingAndSecurity();

    const mode_t original_umask = umask(18U);  // 022 in octal
    EXPECT_THROW(static_cast<void>(StartProcess()), ExecveSuccess);
    EXPECT_EQ(umask(original_umask), 18U);
}

TEST_F(SetSchedulingAndSecurityTest, supplementaryGroupsAreCleared)
{
    RecordProperty(
        "Description", "Verify that supplementary group IDs are explicitly cleared when none are configured");

    config_.deployment_config.sandbox.supplementary_group_ids = {};

    ExpectSuccessfulSchedulingAndSecurity();
    EXPECT_CALL(*g_syscall_mock, setgroups(0, _)).WillOnce(Return(0));

    EXPECT_THROW(static_cast<void>(StartProcess()), ExecveSuccess);
}

class TerminalTest : public StartProcessTest
{
  protected:
    void SetUp() override
    {
        StartProcessTest::SetUp();
        RecordProperty("PartiallyVerifies", "comp_req__launch_man__terminal_support");

        // A regular file stands in for the terminal device, as the test cannot rely on a terminal being available
        const char* const test_tmpdir = std::getenv("TEST_TMPDIR");
        terminal_path_ = std::string{(test_tmpdir != nullptr) ? test_tmpdir : "/tmp"} + "/start_process_terminal";
        const int fd = ::open(terminal_path_.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0600);
        ASSERT_NE(fd, -1);
        static_cast<void>(__real_close(fd));
        config_.deployment_config.sandbox.terminal = terminal_path_;

        ExpectChildProcessStarts();
        ExpectSuccessfulChdir();
        EXPECT_CALL(*g_syscall_mock, sched_setscheduler).Times(AnyNumber()).WillRepeatedly(Return(0));
        EXPECT_CALL(*g_syscall_mock, setgid).Times(AnyNumber()).WillRepeatedly(Return(0));
        EXPECT_CALL(*g_syscall_mock, setgroups).Times(AnyNumber()).WillRepeatedly(Return(0));
        EXPECT_CALL(*g_syscall_mock, setuid).Times(AnyNumber()).WillRepeatedly(Return(0));
    }

    void TearDown() override
    {
        // close() is mocked, so the terminal fd opened by the simulated child is still open
        if (terminal_fd_ > STDERR_FILENO)
        {
            static_cast<void>(__real_close(terminal_fd_));
        }
        static_cast<void>(::unlink(terminal_path_.c_str()));
        StartProcessTest::TearDown();
    }

    /// @return true if @p fd refers to the file at terminal_path_
    bool IsTerminalFile(int fd) const
    {
        struct stat fd_stat{};
        struct stat path_stat{};
        return (__real_fstat(fd, &fd_stat) == 0) && (::stat(terminal_path_.c_str(), &path_stat) == 0) &&
               (fd_stat.st_dev == path_stat.st_dev) && (fd_stat.st_ino == path_stat.st_ino);
    }

    std::string terminal_path_;
    int terminal_fd_{-1};
};

TEST_F(TerminalTest, terminalBecomesStandardFdsOfNewSession)
{
    RecordProperty(
        "Description",
        "Verify that a process with a terminal is started as session leader instead of a new process group, and that "
        "the terminal is opened with the credentials of the component, duplicated to stdin, stdout and stderr and "
        "closed, before the working directory is changed, so a relative working directory cannot affect it");

    // The fd opened for the terminal, as passed to the first dup2()
    const auto is_terminal_fd = Truly([this](int fd) {
        return fd == terminal_fd_;
    });

    EXPECT_CALL(*g_syscall_mock, setpgid).Times(0);
    {
        InSequence seq;
        EXPECT_CALL(*g_syscall_mock, setsid).WillOnce(Return(forked_pid_));
        EXPECT_CALL(*g_syscall_mock, setuid).WillOnce(Return(0));
        EXPECT_CALL(*g_syscall_mock, dup2(Gt(STDERR_FILENO), STDIN_FILENO))
            .WillOnce(DoAll(SaveArg<0>(&terminal_fd_), Return(STDIN_FILENO)));
        EXPECT_CALL(*g_syscall_mock, dup2(is_terminal_fd, STDOUT_FILENO)).WillOnce(Return(STDOUT_FILENO));
        EXPECT_CALL(*g_syscall_mock, dup2(is_terminal_fd, STDERR_FILENO)).WillOnce(Return(STDERR_FILENO));
        EXPECT_CALL(*g_syscall_mock, close(is_terminal_fd)).WillOnce(Return(0));
        EXPECT_CALL(*g_syscall_mock, chdir).WillOnce(Return(0));
    }

    EXPECT_THROW(static_cast<void>(StartProcess()), ExecveSuccess);

    EXPECT_TRUE(IsTerminalFile(terminal_fd_));
}

TEST_F(TerminalTest, setsidFails)
{
    RecordProperty("Description", "Verify that the forked process exits if it cannot start a new session");

    EXPECT_CALL(*g_syscall_mock, setsid).WillOnce(SetErrnoAndReturn(EPERM, -1));
    EXPECT_CALL(*g_syscall_mock, setpgid).Times(0);
    EXPECT_CALL(*g_syscall_mock, dup2).Times(0);

    EXPECT_CALL(*g_syscall_mock, sysexit(EXIT_FAILURE)).WillOnce(Throw(SysExitException{}));

    EXPECT_THROW(static_cast<void>(StartProcess()), SysExitException);
}

TEST_F(TerminalTest, openTerminalFails)
{
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Verify that the forked process exits if the terminal cannot be opened");

    config_.deployment_config.sandbox.terminal = terminal_path_ + "_does_not_exist";

    EXPECT_CALL(*g_syscall_mock, setsid).WillOnce(Return(forked_pid_));
    EXPECT_CALL(*g_syscall_mock, dup2).Times(0);
    EXPECT_CALL(*g_syscall_mock, execve).Times(0);

    EXPECT_CALL(*g_syscall_mock, sysexit(EXIT_FAILURE)).WillOnce(Throw(SysExitException{}));

    EXPECT_THROW(static_cast<void>(StartProcess()), SysExitException);
}

TEST_F(TerminalTest, dup2TerminalFails)
{
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description", "Verify that the forked process exits if the terminal cannot be duplicated to a standard fd");

    EXPECT_CALL(*g_syscall_mock, setsid).WillOnce(Return(forked_pid_));
    EXPECT_CALL(*g_syscall_mock, dup2(_, STDIN_FILENO))
        .WillOnce(DoAll(SaveArg<0>(&terminal_fd_), SetErrnoAndReturn(EBADF, -1)));
    EXPECT_CALL(*g_syscall_mock, execve).Times(0);

    EXPECT_CALL(*g_syscall_mock, sysexit(EXIT_FAILURE)).WillOnce(Throw(SysExitException{}));

    EXPECT_THROW(static_cast<void>(StartProcess()), SysExitException);
}

TEST_F(TerminalTest, dup2TerminalRetriesOnEintr)
{
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Verify that duplicating the terminal is retried when interrupted by a signal");

    EXPECT_CALL(*g_syscall_mock, setsid).WillOnce(Return(forked_pid_));
    EXPECT_CALL(*g_syscall_mock, dup2(_, STDIN_FILENO))
        .WillOnce(DoAll(SaveArg<0>(&terminal_fd_), SetErrnoAndReturn(EINTR, -1)))
        .WillOnce(Return(STDIN_FILENO));
    EXPECT_CALL(*g_syscall_mock, dup2(_, STDOUT_FILENO)).WillOnce(Return(STDOUT_FILENO));
    EXPECT_CALL(*g_syscall_mock, dup2(_, STDERR_FILENO)).WillOnce(Return(STDERR_FILENO));
    EXPECT_CALL(*g_syscall_mock, close(_)).WillOnce(Return(0));

    EXPECT_THROW(static_cast<void>(StartProcess()), ExecveSuccess);
}

TEST_F(TerminalTest, terminalOpenedAsStandardFdIsKept)
{
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty(
        "Description",
        "Verify that a terminal that is opened as a standard fd, because the Launch Manager runs without stdin, is not "
        "duplicated onto itself and not closed, and is duplicated to the other standard fds");

    // Without stdin, open() returns the lowest free fd, STDIN_FILENO, for the terminal
    const int saved_stdin = ::dup(STDIN_FILENO);
    ASSERT_NE(saved_stdin, -1);
    ASSERT_EQ(__real_close(STDIN_FILENO), 0);

    EXPECT_CALL(*g_syscall_mock, setsid).WillOnce(Return(forked_pid_));
    EXPECT_CALL(*g_syscall_mock, dup2(_, STDIN_FILENO)).Times(0);
    EXPECT_CALL(*g_syscall_mock, dup2(STDIN_FILENO, STDOUT_FILENO)).WillOnce(Return(STDOUT_FILENO));
    EXPECT_CALL(*g_syscall_mock, dup2(STDIN_FILENO, STDERR_FILENO)).WillOnce(Return(STDERR_FILENO));
    EXPECT_CALL(*g_syscall_mock, close(_)).Times(0);

    EXPECT_THROW(static_cast<void>(StartProcess()), ExecveSuccess);

    // Restore stdin of the test before checking, so a failed check does not leave it pointing at the terminal file
    const bool stdin_is_terminal = IsTerminalFile(STDIN_FILENO);
    ASSERT_EQ(__real_dup2(saved_stdin, STDIN_FILENO), STDIN_FILENO);
    static_cast<void>(__real_close(saved_stdin));
    EXPECT_TRUE(stdin_is_terminal);
}

TEST_F(StartProcessTest, noTerminalKeepsSessionAndStandardFds)
{
    RecordProperty("PartiallyVerifies", "comp_req__launch_man__terminal_support");
    RecordProperty(
        "Description",
        "Verify that a process without a terminal gets a new process group in the session of the Launch Manager and "
        "inherits its stdin, stdout and stderr");

    config_.deployment_config.sandbox.terminal = std::nullopt;

    ExpectChildProcessStarts();
    ExpectSuccessfulSchedulingAndSecurity();
    ExpectSuccessfulChdir();
    EXPECT_CALL(*g_syscall_mock, setpgid(0, forked_pid_)).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setsid).Times(0);
    EXPECT_CALL(*g_syscall_mock, dup2).Times(0);

    EXPECT_THROW(static_cast<void>(StartProcess()), ExecveSuccess);
}

TEST_F(StartProcessTest, chdirFails)
{
    RecordProperty("Description", "Verify that the forked process exits if changing the working dir fails");

    ExpectChildProcessStarts();
    ExpectSuccessfulSchedulingAndSecurity();
    EXPECT_CALL(*g_syscall_mock, chdir).WillOnce(Return(-1));

    EXPECT_CALL(*g_syscall_mock, sysexit(EXIT_FAILURE)).WillOnce(Throw(SysExitException{}));

    EXPECT_THROW(static_cast<void>(StartProcess()), SysExitException);
}

TEST_F(StartProcessTest, changeSecurityPolicyFails)
{
    RecordProperty("Description", "Verify that the forked process exits if changing the security policy fails");

    config_.deployment_config.sandbox.security_policy = "security";

    ExpectChildProcessStarts();
    ExpectSuccessfulSchedulingAndSecurity();
    ExpectSuccessfulChdir();
    EXPECT_CALL(*g_syscall_mock, setSecurityPolicy).WillOnce(Return(-1));

    EXPECT_CALL(*g_syscall_mock, sysexit(EXIT_FAILURE)).WillOnce(Throw(SysExitException{}));

    EXPECT_THROW(static_cast<void>(StartProcess()), SysExitException);
}

TEST_F(StartProcessTest, setRLimitFails)
{
    RecordProperty("Description", "Verify that the forked process exits if setting a limit fails");

    config_.deployment_config.sandbox.rlimits = {
        {RLIMIT_CPU, {500, 500}},
    };

    ExpectChildProcessStarts();
    ExpectSuccessfulSchedulingAndSecurity();
    ExpectSuccessfulChdir();
    EXPECT_CALL(*g_syscall_mock, setrlimit).WillOnce(Return(-1));

    EXPECT_CALL(*g_syscall_mock, sysexit(EXIT_FAILURE)).WillOnce(Throw(SysExitException{}));

    EXPECT_THROW(static_cast<void>(StartProcess()), SysExitException);
}

TEST_F(StartProcessTest, noRlimitsConfiguredSkipsSetrlimit)
{
    RecordProperty("Description", "Verify that setrlimit is not called when no rlimits are configured");

    ExpectChildProcessStarts();
    ExpectSuccessfulSchedulingAndSecurity();
    ExpectSuccessfulChdir();
    EXPECT_CALL(*g_syscall_mock, setrlimit).Times(0);
    EXPECT_CALL(*g_syscall_mock, execve).Times(AtMost(1));

    EXPECT_THROW(static_cast<void>(StartProcess()), ExecveSuccess);
}

TEST_F(StartProcessTest, setRLimitZeroIsApplied)
{
    RecordProperty("Description", "Verify that a configured rlimit of 0 is applied via setrlimit");

    config_.deployment_config.sandbox.rlimits = {
        {RLIMIT_CORE, {0, 0}},
    };

    ExpectChildProcessStarts();
    ExpectSuccessfulSchedulingAndSecurity();
    ExpectSuccessfulChdir();
    EXPECT_CALL(
        *g_syscall_mock, setrlimit(RLIMIT_CORE, AllOf(Field(&rlimit::rlim_cur, 0U), Field(&rlimit::rlim_max, 0U))))
        .WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, execve).Times(AtMost(1));

    EXPECT_THROW(static_cast<void>(StartProcess()), ExecveSuccess);
}

TEST_F(StartProcessTest, setRLimitPassesPreResolvedValuesUnchanged)
{
    RecordProperty(
        "Description",
        "Verify that applyResourceLimits() passes the resource and limit through to setrlimit() unchanged.");

    config_.deployment_config.sandbox.rlimits = {
        {RLIMIT_FSIZE, {1024U, RLIM_INFINITY}},
    };

    ExpectChildProcessStarts();
    ExpectSuccessfulSchedulingAndSecurity();
    ExpectSuccessfulChdir();
    EXPECT_CALL(
        *g_syscall_mock,
        setrlimit(
            RLIMIT_FSIZE,
            AllOf(Field(&rlimit::rlim_cur, static_cast<rlim_t>(1024U)), Field(&rlimit::rlim_max, RLIM_INFINITY))))
        .WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, execve).Times(AtMost(1));

    EXPECT_THROW(static_cast<void>(StartProcess()), ExecveSuccess);
}

TEST_F(StartProcessTest, rlimitsAppliedBeforePrivilegeDrop)
{
    RecordProperty(
        "Description",
        "Regression guard for the ordering defect where rlimits were applied after setuid()/setgid(): raising a "
        "hard limit requires privilege, so setrlimit must be called before setuid.");

    config_.deployment_config.sandbox.rlimits = {
        {RLIMIT_NOFILE, {1024, 1024}},
    };

    ExpectChildProcessStarts();
    ExpectSuccessfulChdir();

    EXPECT_CALL(*g_syscall_mock, setpgid).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, sched_setscheduler).WillOnce(Return(0));

    {
        InSequence seq;
        EXPECT_CALL(*g_syscall_mock, setrlimit(RLIMIT_NOFILE, _)).WillOnce(Return(0));
        EXPECT_CALL(*g_syscall_mock, setgid).WillOnce(Return(0));
        EXPECT_CALL(*g_syscall_mock, setgroups(_, _)).WillOnce(Return(0));
        EXPECT_CALL(*g_syscall_mock, setuid).WillOnce(Return(0));
    }

    EXPECT_THROW(static_cast<void>(StartProcess()), ExecveSuccess);
}

TEST_F(StartProcessTest, execveFails)
{
    RecordProperty("Description", "Verify that the forked process exits if execve fails");

    ExpectChildProcessStarts();
    ExpectSuccessfulSchedulingAndSecurity();
    ExpectSuccessfulChdir();
    EXPECT_CALL(*g_syscall_mock, execve).WillOnce(Return(-1));

    EXPECT_CALL(*g_syscall_mock, sysexit(EXIT_FAILURE)).WillOnce(Throw(SysExitException{}));

    EXPECT_THROW(static_cast<void>(StartProcess()), SysExitException);
}

TEST_F(StartProcessTest, startProcessChildSuccess)
{
    RecordProperty("Description", "Verify that when startProcess succeeds, the forked process is configured correctly");

    const int scheduler = SCHED_FIFO;
    const int uid = 11;
    const int gid = 13;
    const std::vector<gid_t> sgids = {1, 2, 3};
    const std::uint64_t mem_limit = 4096;
    const std::uint32_t cpu_limit = 500;
    const std::uint64_t affinity_mask = 0x8000000000000005U;
    const std::string security_policy = "security";
    const std::vector<std::string> args_in = {"-c 2", "--argument yes"};
    const std::vector<std::string> expected_launch_args = {
        config_.deployment_config.process_command.executablePath(), args_in[0], args_in[1]};

    config_.component_properties.application_profile.application_type = configuration::ApplicationType::Reporting;
    config_.deployment_config.sandbox.scheduling_policy = scheduler;
    config_.deployment_config.sandbox.uid = uid;
    config_.deployment_config.sandbox.gid = gid;
    config_.deployment_config.sandbox.supplementary_group_ids = sgids;
    config_.deployment_config.sandbox.rlimits = {
        {RLIMIT_AS, {mem_limit, mem_limit}},
        {RLIMIT_CPU, {cpu_limit, RLIM_INFINITY}},
    };
    config_.deployment_config.sandbox.affinity_mask = affinity_mask;
    config_.deployment_config.sandbox.security_policy = security_policy;
    config_.deployment_config.environmental_variables.add("environment", "yes");
    config_.deployment_config.environmental_variables.add("errors", "no");
    config_.deployment_config.process_command =
        configuration::ProcessCommand{config_.deployment_config.process_command.executablePath(), args_in};

    UseComms();

    EXPECT_CALL(*g_syscall_mock, fork).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, getpid).WillRepeatedly(Return(forked_pid_));
    EXPECT_CALL(*g_syscall_mock, dup2(kCommsFd, IpcCommsSync::sync_fd)).WillOnce(Return(IpcCommsSync::sync_fd));
    EXPECT_CALL(*g_syscall_mock, fcntl(IpcCommsSync::sync_fd, F_SETFD, _)).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setpgid(0, forked_pid_));
    EXPECT_CALL(*g_syscall_mock, sched_setscheduler(0, scheduler, _)).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setaffinity(affinity_mask)).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setuid(uid)).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setgid(gid)).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, setgroups(sgids.size(), CArrayMatches(sgids))).WillOnce(Return(0));
    EXPECT_CALL(*g_syscall_mock, chdir(StrEq("/tmp"))).WillOnce(Return(0));
    EXPECT_CALL(
        *g_syscall_mock,
        setrlimit(RLIMIT_AS, AllOf(Field(&rlimit::rlim_cur, mem_limit), Field(&rlimit::rlim_max, mem_limit))));
    EXPECT_CALL(
        *g_syscall_mock,
        setrlimit(RLIMIT_CPU, AllOf(Field(&rlimit::rlim_cur, cpu_limit), Field(&rlimit::rlim_max, RLIM_INFINITY))));
    EXPECT_CALL(*g_syscall_mock, setSecurityPolicy(StrEq(security_policy.data()))).WillOnce(Return(0));
    EXPECT_CALL(
        *g_syscall_mock,
        execve(
            StrEq(expected_launch_args[0]),
            ArgvMatches(expected_launch_args),
            config_.deployment_config.environmental_variables.envp()))
        .WillOnce(Throw(ExecveSuccess{}));

    EXPECT_CALL(*g_syscall_mock, sysexit).Times(0);  // No failures

    EXPECT_THROW(static_cast<void>(StartProcess()), ExecveSuccess);
}
