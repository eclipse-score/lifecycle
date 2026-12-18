/********************************************************************************
 * Copyright (c) 2025 Contributors to the Eclipse Foundation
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

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <memory>
#include <thread>

#include "score/mw/launch_manager/osal/details/linux/linux_os_handler.hpp"

#include "score/mw/launch_manager/osal/mock_process_termination_listener.hpp"
#include "score/os/mocklib/sys_wait_mock.h"

using namespace testing;
using namespace score::mw::lifecycle::internal::osal;

namespace
{

class OsHandlerTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "interface-test");
        RecordProperty("DerivationTechnique", "explorative-testing");
    }

    StrictMock<MockProcessTerminationListener> listener_;
    score::os::MockGuard<score::os::SysWaitMock> sys_wait_mock_;
    std::unique_ptr<LinuxOsHandler> sut_;
};

TEST_F(OsHandlerTest, WaitReturnsProcessId_ListenerIsNotified)
{
    RecordProperty(
        "Description",
        "When sys_wait returns a valid pid, OsHandler notifies the listener with the pid and the wait status.");

    // given
    constexpr int32_t kExitStatus = 42;
    EXPECT_CALL(listener_, onProcessTerminated(1000, kExitStatus)).Times(1);

    // sys_wait returns pid 1000 once, then blocks with error
    EXPECT_CALL(*sys_wait_mock_, wait(_))
        .WillOnce([](std::int32_t* stat_loc) -> score::cpp::expected<pid_t, score::os::Error> {
            *stat_loc = kExitStatus;
            return 1000;
        })
        .WillRepeatedly(Return(score::cpp::unexpected(score::os::Error::createFromErrno(ECHILD))));

    // when
    sut_ = LinuxOsHandler::create(listener_, *sys_wait_mock_);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    sut_.reset();
}

TEST_F(OsHandlerTest, WaitReturnsError_OsHandlerSleepsAndDoesNotNotifyListener)
{
    RecordProperty("Description", "When sys_wait returns an error, OsHandler sleeps and does not notify the listener.");

    // given
    EXPECT_CALL(*sys_wait_mock_, wait(_))
        .WillRepeatedly(Return(score::cpp::unexpected(score::os::Error::createFromErrno(ECHILD))));

    // when
    sut_ = LinuxOsHandler::create(listener_, *sys_wait_mock_);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    sut_.reset();

    // then — StrictMock ensures onProcessTerminated() was never called
}

TEST_F(OsHandlerTest, WaitReturnsZeroPid_OsHandlerSleepsAndDoesNotNotifyListener)
{
    RecordProperty("Description", "When sys_wait returns pid 0, OsHandler sleeps and does not notify the listener.");

    // given
    EXPECT_CALL(*sys_wait_mock_, wait(_)).WillRepeatedly(Return(score::cpp::expected<pid_t, score::os::Error>{0}));

    // when
    sut_ = LinuxOsHandler::create(listener_, *sys_wait_mock_);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    sut_.reset();

    // then — StrictMock ensures onProcessTerminated() was never called
}

TEST_F(OsHandlerTest, WaitReturnsErrorThenProcessId_HandlerRecoversAndNotifiesListener)
{
    RecordProperty(
        "Description",
        "When sys_wait first returns an error and then a valid pid, OsHandler resumes processing and "
        "notifies the listener.");

    // given
    std::atomic_bool notified{false};
    EXPECT_CALL(listener_, onProcessTerminated(5000, 7)).WillOnce([&notified](ProcessID, std::int32_t) {
        notified = true;
    });

    EXPECT_CALL(*sys_wait_mock_, wait(_))
        .WillOnce(Return(score::cpp::unexpected(score::os::Error::createFromErrno(ECHILD))))
        .WillOnce([](std::int32_t* stat_loc) -> score::cpp::expected<pid_t, score::os::Error> {
            *stat_loc = 7;
            return 5000;
        })
        .WillRepeatedly(Return(score::cpp::unexpected(score::os::Error::createFromErrno(ECHILD))));

    // when
    sut_ = LinuxOsHandler::create(listener_, *sys_wait_mock_);
    std::this_thread::sleep_for(OS_HANDLER_LOOP_DELAY + std::chrono::milliseconds(50));
    sut_.reset();

    // then
    EXPECT_TRUE(notified);
}

TEST_F(OsHandlerTest, WaitReturnsStoppedOrContinuedStatus_ListenerIsNotNotified)
{
    RecordProperty(
        "Description",
        "When sys_wait reports a stopped or continued child, OsHandler must not treat the process as terminated.");

    // given
    constexpr int32_t kStoppedStatus = 0x7f | (SIGSTOP << 8);
    constexpr int32_t kContinuedStatus = 0xffff;
    EXPECT_CALL(*sys_wait_mock_, wait(_))
        .WillOnce([](std::int32_t* stat_loc) -> score::cpp::expected<pid_t, score::os::Error> {
            *stat_loc = kStoppedStatus;
            return 6000;
        })
        .WillOnce([](std::int32_t* stat_loc) -> score::cpp::expected<pid_t, score::os::Error> {
            *stat_loc = kContinuedStatus;
            return 6000;
        })
        .WillRepeatedly(Return(score::cpp::unexpected(score::os::Error::createFromErrno(ECHILD))));

    // when
    sut_ = LinuxOsHandler::create(listener_, *sys_wait_mock_);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    sut_.reset();

    // then — StrictMock ensures onProcessTerminated() was never called
}

}  // namespace
