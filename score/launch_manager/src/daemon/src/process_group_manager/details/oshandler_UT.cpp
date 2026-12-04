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
#include <memory>
#include <thread>

#include "score/mw/launch_manager/process_group_manager/details/os_handler.hpp"

#include "score/mw/launch_manager/common/constants.hpp"
#include "score/mw/launch_manager/process_group_manager/details/mock_component.hpp"
#include "score/mw/launch_manager/process_group_manager/details/mock_component_controller.hpp"
#include "score/mw/launch_manager/process_group_manager/details/safe_process_map.hpp"
#include "score/os/mocklib/sys_wait_mock.h"

using namespace testing;
using namespace score::mw::lifecycle::internal;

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

    static constexpr uint32_t kCapacity = 32U;

    MockComponentController ccontroller_;
    MockComponent component_;
    SafeProcessMap process_map_{kCapacity, ccontroller_};
    score::os::MockGuard<score::os::SysWaitMock> sys_wait_mock_;
    std::unique_ptr<OsHandler> sut_;
};

TEST_F(OsHandlerTest, WaitReturnsProcessId_FindTerminatedIsCalled)
{
    RecordProperty(
        "Description",
        "When sys_wait returns a valid pid, OsHandler calls findTerminated and the termination callback "
        "is invoked.");

    // given — insert a callback for pid 1000
    process_map_.insertIfNotTerminated(1000, &component_);

    constexpr int32_t kExitStatus = 42;
    EXPECT_CALL(ccontroller_, terminated(_, _, kExitStatus)).Times(AtLeast(1));

    // sys_wait returns pid 1000 once, then blocks with error
    EXPECT_CALL(*sys_wait_mock_, wait(_))
        .WillOnce([](std::int32_t* stat_loc) -> score::cpp::expected<pid_t, score::os::Error> {
            *stat_loc = kExitStatus;
            return 1000;
        })
        .WillRepeatedly(Return(score::cpp::unexpected(score::os::Error::createFromErrno(ECHILD))));

    // when
    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    sut_.reset();
}

TEST_F(OsHandlerTest, WaitReturnsError_OsHandlerSleepsAndDoesNotCallFindTerminated)
{
    RecordProperty("Description", "When sys_wait returns an error, OsHandler sleeps and does not call findTerminated.");

    // given — insert a callback that should NOT be invoked
    process_map_.insertIfNotTerminated(2000, &component_);

    EXPECT_CALL(*sys_wait_mock_, wait(_))
        .WillRepeatedly(Return(score::cpp::unexpected(score::os::Error::createFromErrno(ECHILD))));

    // when
    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    sut_.reset();

    // then — StrictMock ensures terminated() was never called
}

TEST_F(OsHandlerTest, WaitReturnsZeroPid_OsHandlerSleepsAndDoesNotCallFindTerminated)
{
    RecordProperty("Description", "When sys_wait returns pid 0, OsHandler sleeps and does not call findTerminated.");

    // given
    StrictMock<MockComponent> callback;
    process_map_.insertIfNotTerminated(3000, &callback);

    EXPECT_CALL(*sys_wait_mock_, wait(_)).WillRepeatedly(Return(score::cpp::expected<pid_t, score::os::Error>{0}));

    // when
    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    sut_.reset();

    // then — StrictMock ensures terminated() was never called
}

TEST_F(OsHandlerTest, WaitReturnsProcessIdBeforeRegistration_LaterRegistrationReceivesStoredTermination)
{
    RecordProperty(
        "Description",
        "Covers the race where a child terminates before the process has been registered in "
        "SafeProcessMap. OsHandler sees the pid first, stores the terminated state, and a later "
        "insertIfNotTerminated call must immediately return the stored exit status to the caller.");

    // given
    // Simulate the OS reporting that pid 4000 has already exited.
    // At this point nothing has been inserted into SafeProcessMap yet.
    std::atomic_bool first_wait_seen{false};

    EXPECT_CALL(*sys_wait_mock_, wait(_))
        .WillOnce([&first_wait_seen](std::int32_t* stat_loc) -> score::cpp::expected<pid_t, score::os::Error> {
            *stat_loc = 99;
            first_wait_seen.store(true);
            return 4000;
        })
        .WillRepeatedly(Return(score::cpp::unexpected(score::os::Error::createFromErrno(ECHILD))));

    // when
    // Start OsHandler and wait until its background thread has observed that terminated pid.
    // That should cause OsHandler to call SafeProcessMap::findTerminated(4000, 99), which stores
    // "pid 4000 already terminated with status 99" because no callback is registered yet.
    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_);
    while (!first_wait_seen.load())
    {
        std::this_thread::yield();
    }
    // Allow OsHandler thread to complete findTerminated() after wait() returned.
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    // then
    // Register the process after the termination has already been observed.
    // insertIfNotTerminated must detect the previously stored termination and return kMatched with the saved exit
    // status instead of creating a new live entry. Handling the termination is up to the caller, so the controller
    // is not notified.
    EXPECT_CALL(ccontroller_, terminated(_, _, _)).Times(0);
    const SafeProcessMapInsertResult result = process_map_.insertIfNotTerminated(4000, &component_);
    EXPECT_EQ(result.type, score::mw::lifecycle::internal::SafeProcessMapReturnType::kMatched);
    EXPECT_EQ(result.exit_status, 99);

    sut_.reset();
}

TEST_F(OsHandlerTest, WaitReturnsUnknownPidWhenMapIsFull_OutOfResourcesPathDoesNotNotifyCallbacks)
{
    RecordProperty(
        "Description",
        "When sys_wait reports an unknown pid and the map is full, OsHandler takes the out-of-resources "
        "path without notifying tracked callbacks.");

    // given
    StrictMock<MockComponent> callbacks[kCapacity];
    for (uint32_t i = 0; i < kCapacity; ++i)
    {
        ASSERT_EQ(
            process_map_.insertIfNotTerminated(static_cast<int32_t>(i + 1U), &callbacks[i]).type,
            score::mw::lifecycle::internal::SafeProcessMapReturnType::kInserted);
    }

    EXPECT_CALL(*sys_wait_mock_, wait(_))
        .WillOnce([](std::int32_t* stat_loc) -> score::cpp::expected<pid_t, score::os::Error> {
            *stat_loc = 17;
            return 9999;
        })
        .WillRepeatedly(Return(score::cpp::unexpected(score::os::Error::createFromErrno(ECHILD))));

    // when
    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    sut_.reset();

    // then — StrictMock ensures no tracked callback was invoked
}

TEST_F(OsHandlerTest, WaitReturnsErrorThenProcessId_HandlerRecoversAndInvokesCallback)
{
    RecordProperty(
        "Description",
        "When sys_wait first returns an error and then a valid pid, OsHandler resumes processing and "
        "invokes the callback.");

    // given
    process_map_.insertIfNotTerminated(5000, &component_);

    EXPECT_CALL(ccontroller_, terminated(_, _, 7)).Times(AtLeast(1));

    EXPECT_CALL(*sys_wait_mock_, wait(_))
        .WillOnce(Return(score::cpp::unexpected(score::os::Error::createFromErrno(ECHILD))))
        .WillOnce([](std::int32_t* stat_loc) -> score::cpp::expected<pid_t, score::os::Error> {
            *stat_loc = 7;
            return 5000;
        })
        .WillRepeatedly(Return(score::cpp::unexpected(score::os::Error::createFromErrno(ECHILD))));

    // when
    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_);
    std::this_thread::sleep_for(OS_HANDLER_LOOP_DELAY + std::chrono::milliseconds(50));
    sut_.reset();
}

TEST_F(OsHandlerTest, WaitReturnsStoppedOrContinuedStatus_FindTerminatedIsNotCalled)
{
    RecordProperty(
        "Description",
        "When sys_wait reports a stopped or continued child, OsHandler must not treat the process as terminated.");

    // given
    StrictMock<MockComponent> callback;
    process_map_.insertIfNotTerminated(6000, &callback);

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
    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    sut_.reset();

    // then — StrictMock ensures terminated() was never called
}

TEST_F(OsHandlerTest, DestroyedWhileSleepingAfterWaitError_SleepIsInterrupted)
{
    RecordProperty(
        "Description",
        "When the OsHandler is destroyed while sleeping after a failed wait, the sleep ends early and the "
        "destructor does not wait for the full loop delay.");

    // given — sys_wait reports no children, so the thread enters its sleep between iterations
    std::atomic_bool wait_called{false};
    EXPECT_CALL(*sys_wait_mock_, wait(_))
        .WillRepeatedly([&wait_called](std::int32_t*) -> score::cpp::expected<pid_t, score::os::Error> {
            wait_called = true;
            return score::cpp::unexpected(score::os::Error::createFromErrno(ECHILD));
        });

    // A loop delay far beyond any test timeout: if the sleep were not interrupted, the destructor would block
    // and the test would time out. No assertion on elapsed time is needed, so the test does not depend on
    // the speed of the machine.
    constexpr std::chrono::hours kLongLoopDelay{1};
    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_, kLongLoopDelay);
    while (!wait_called)
    {
        std::this_thread::yield();
    }

    // when
    sut_.reset();

    // then — reaching this point at all means the sleep was interrupted; otherwise the test times out
}

}  // namespace
