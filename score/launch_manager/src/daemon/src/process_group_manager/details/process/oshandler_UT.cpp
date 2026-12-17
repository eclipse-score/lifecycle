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

#include <pthread.h>
#include <sys/types.h>
#include <unistd.h>
#include <signal.h>
#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <thread>

#include "score/mw/launch_manager/common/constants.hpp"
#include "score/mw/launch_manager/process_group_manager/details/mock_component_controller.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/os_handler.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/safe_process_map.hpp"
#include "score/mw/launch_manager/process_group_manager/mock_component.hpp"
#include "score/mw/launch_manager/watchdog/critical_error.hpp"
#include "score/mw/launch_manager/watchdog/mock_critical_error.hpp"
#include "score/os/mocklib/sys_wait_mock.h"
#include "score/os/utils/mocklib/signalmock.h"

using namespace testing;
using namespace score::mw::lifecycle::internal;

namespace
{

using WaitResult = score::cpp::expected<pid_t, score::os::Error>;
using SigResult = score::cpp::expected<std::int32_t, score::os::Error>;

constexpr std::chrono::seconds kTimeout{5};

/// @brief A waitpid() result for a child process that terminated with the given status.
auto terminatedChild(const pid_t pid, const std::int32_t status)
{
    return [pid, status](pid_t, std::int32_t* stat_loc, std::int32_t) -> WaitResult {
        *stat_loc = status;
        return pid;
    };
}

/// @brief A waitpid() result when there is no child process.
WaitResult noChildren()
{
    return score::cpp::unexpected(score::os::Error::createFromErrno(ECHILD));
}

/// @return True for a SIGCHLD action that is neither ignored nor default, and not raised for stopped children.
bool isCollectingAction(const struct sigaction& action)
{
    return (action.sa_handler != SIG_IGN) && (action.sa_handler != SIG_DFL) && ((action.sa_flags & SA_NOCLDSTOP) != 0);
}

/// @return True for an action that ignores the signal.
bool isIgnoringAction(const struct sigaction& action)
{
    return action.sa_handler == SIG_IGN;
}

class OsHandlerTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "interface-test");
        RecordProperty("DerivationTechnique", "explorative-testing");

        // Like the Launch Manager, block SIGCHLD before the OsHandler thread is started, so that the thread
        // inherits the mask and only it receives SIGCHLD.
        sigset_t child_signal{};
        ASSERT_EQ(sigemptyset(&child_signal), 0);
        ASSERT_EQ(sigaddset(&child_signal, SIGCHLD), 0);
        ASSERT_EQ(pthread_sigmask(SIG_BLOCK, &child_signal, &previous_mask_), 0);
    }

    void TearDown() override
    {
        sut_.reset();
        // A SIGCHLD that is still pending is discarded when it is unblocked, SIGCHLD is ignored by default.
        static_cast<void>(pthread_sigmask(SIG_SETMASK, &previous_mask_, nullptr));
    }

    /// @brief Sends SIGCHLD to the process, as the kernel does when a child process terminates.
    static void raiseChildSignal()
    {
        ASSERT_EQ(kill(getpid(), SIGCHLD), 0);
    }

    static constexpr uint32_t kCapacity = 32U;
    MockComponentController ccontroller_;
    MockComponent component_;
    SafeProcessMap process_map_{kCapacity, ccontroller_};
    score::os::MockGuard<score::os::SysWaitMock> sys_wait_mock_;
    std::unique_ptr<OsHandler> sut_;
    sigset_t previous_mask_{};
};

TEST_F(OsHandlerTest, WaitReturnsProcessId_FindTerminatedIsCalled)
{
    RecordProperty(
        "Description",
        "When waitpid returns a valid pid, OsHandler calls findTerminated and the termination callback "
        "is invoked.");

    // given — insert a callback for pid 1000
    process_map_.insertIfNotTerminated(1000, &component_);

    constexpr int32_t kExitStatus = 42;
    std::promise<void> reported;
    EXPECT_CALL(ccontroller_, terminated(_, _, kExitStatus)).WillOnce(InvokeWithoutArgs([&reported]() {
        reported.set_value();
    }));

    // waitpid returns pid 1000 once, then there are no children any more
    EXPECT_CALL(*sys_wait_mock_, waitpid(-1, _, WNOHANG))
        .WillOnce(terminatedChild(1000, kExitStatus))
        .WillRepeatedly(Return(noChildren()));

    // when
    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_);

    // then
    EXPECT_EQ(reported.get_future().wait_for(kTimeout), std::future_status::ready);
}

TEST_F(OsHandlerTest, WaitReturnsError_FindTerminatedIsNotCalled)
{
    RecordProperty("Description", "When waitpid returns an error, OsHandler does not call findTerminated.");

    // given — insert a callback that should NOT be invoked
    process_map_.insertIfNotTerminated(2000, &component_);
    EXPECT_CALL(*sys_wait_mock_, waitpid(_, _, _)).WillRepeatedly(Return(noChildren()));

    // when
    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_);
    raiseChildSignal();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    sut_.reset();

    // then — StrictMock ensures terminated() was never called
}

TEST_F(OsHandlerTest, WaitReturnsZeroPid_FindTerminatedIsNotCalled)
{
    RecordProperty(
        "Description",
        "When waitpid returns pid 0, because no child process has terminated, OsHandler does not call "
        "findTerminated.");

    // given
    StrictMock<MockComponent> callback;
    process_map_.insertIfNotTerminated(3000, &callback);
    EXPECT_CALL(*sys_wait_mock_, waitpid(_, _, _)).WillRepeatedly(Return(WaitResult{0}));

    // when
    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_);
    raiseChildSignal();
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
    std::promise<void> collected;
    EXPECT_CALL(*sys_wait_mock_, waitpid(_, _, _))
        .WillOnce(terminatedChild(4000, 99))
        .WillOnce(InvokeWithoutArgs([&collected]() {
            // Called after findTerminated(4000, 99) has returned.
            collected.set_value();
            return noChildren();
        }))
        .WillRepeatedly(Return(noChildren()));

    // when
    // Start OsHandler and wait until it has collected that terminated pid.
    // That should cause OsHandler to call SafeProcessMap::findTerminated(4000, 99), which stores
    // "pid 4000 already terminated with status 99" because no callback is registered yet.
    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_);
    ASSERT_EQ(collected.get_future().wait_for(kTimeout), std::future_status::ready);

    // then
    // Register the process after the termination has already been observed.
    // insertIfNotTerminated must detect the previously stored termination and return kMatched with the saved exit
    // status instead of creating a new live entry. Handling the termination is up to the caller, so the controller
    // is not notified.
    EXPECT_CALL(ccontroller_, terminated(_, _, _)).Times(0);
    const SafeProcessMapInsertResult result = process_map_.insertIfNotTerminated(4000, &component_);
    EXPECT_EQ(result.type, score::mw::lifecycle::internal::SafeProcessMapReturnType::kMatched);
    EXPECT_EQ(result.exit_status, 99);
}

TEST_F(OsHandlerTest, WaitReturnsUnknownPidWhenMapIsFull_OutOfResourcesPathDoesNotNotifyCallbacks)
{
    RecordProperty(
        "Description",
        "When waitpid reports an unknown pid and the map is full, OsHandler takes the out-of-resources "
        "path without notifying tracked callbacks.");

    // given
    StrictMock<MockComponent> callbacks[kCapacity];
    for (uint32_t i = 0; i < kCapacity; ++i)
    {
        ASSERT_EQ(
            process_map_.insertIfNotTerminated(static_cast<int32_t>(i + 1U), &callbacks[i]).type,
            score::mw::lifecycle::internal::SafeProcessMapReturnType::kInserted);
    }

    std::promise<void> collected;
    EXPECT_CALL(*sys_wait_mock_, waitpid(_, _, _))
        .WillOnce(terminatedChild(9999, 17))
        .WillOnce(InvokeWithoutArgs([&collected]() {
            collected.set_value();
            return noChildren();
        }))
        .WillRepeatedly(Return(noChildren()));

    // when
    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_);
    ASSERT_EQ(collected.get_future().wait_for(kTimeout), std::future_status::ready);
    sut_.reset();

    // then — StrictMock ensures no tracked callback was invoked
}

TEST_F(OsHandlerTest, SigchldAfterError_CollectsTerminatedChild)
{
    RecordProperty(
        "Description",
        "When waitpid first finds no child process and a child terminates later, OsHandler collects it on the "
        "next SIGCHLD and invokes the callback.");

    // given
    process_map_.insertIfNotTerminated(5000, &component_);

    std::promise<void> first_collection_done;
    std::promise<void> reported;
    EXPECT_CALL(ccontroller_, terminated(_, _, 7)).WillOnce(InvokeWithoutArgs([&reported]() {
        reported.set_value();
    }));

    EXPECT_CALL(*sys_wait_mock_, waitpid(_, _, _))
        .WillOnce(InvokeWithoutArgs([&first_collection_done]() {
            first_collection_done.set_value();
            return noChildren();
        }))
        .WillOnce(terminatedChild(5000, 7))
        .WillRepeatedly(Return(noChildren()));

    // when
    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_);
    ASSERT_EQ(first_collection_done.get_future().wait_for(kTimeout), std::future_status::ready);
    raiseChildSignal();

    // then
    EXPECT_EQ(reported.get_future().wait_for(kTimeout), std::future_status::ready);
}

TEST_F(OsHandlerTest, OneSigchldForSeveralTerminatedChildren_CollectsAllOfThem)
{
    RecordProperty(
        "Description",
        "Pending signals are not queued, so one SIGCHLD can stand for several terminated child processes. "
        "OsHandler collects all of them and reports each termination to SafeProcessMap.");

    // given
    StrictMock<MockComponent> first_child;
    StrictMock<MockComponent> second_child;
    process_map_.insertIfNotTerminated(6001, &first_child);
    process_map_.insertIfNotTerminated(6002, &second_child);

    std::atomic<std::uint32_t> terminations{0U};
    std::promise<void> both_reported;
    EXPECT_CALL(ccontroller_, terminated(_, _, _)).Times(2).WillRepeatedly(InvokeWithoutArgs([&]() {
        if (++terminations == 2U)
        {
            both_reported.set_value();
        }
    }));

    std::promise<void> first_collection_done;
    EXPECT_CALL(*sys_wait_mock_, waitpid(-1, _, WNOHANG))
        .WillOnce(InvokeWithoutArgs([&first_collection_done]() {
            first_collection_done.set_value();
            return WaitResult{0};
        }))
        .WillOnce(terminatedChild(6001, 0))
        .WillOnce(terminatedChild(6002, 0))
        .WillRepeatedly(Return(WaitResult{0}));

    // when
    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_);
    ASSERT_EQ(first_collection_done.get_future().wait_for(kTimeout), std::future_status::ready);
    raiseChildSignal();

    // then
    EXPECT_EQ(both_reported.get_future().wait_for(kTimeout), std::future_status::ready);
}

TEST_F(OsHandlerTest, ChildrenStillRunning_DestructionReturns)
{
    RecordProperty(
        "Description",
        "OsHandler never waits for running child processes: its destruction returns while child processes are "
        "still running, as after a fast shutdown.");

    // given — a child process is running, so none has terminated
    std::promise<void> waiting;
    EXPECT_CALL(*sys_wait_mock_, waitpid(-1, _, WNOHANG))
        .WillOnce(InvokeWithoutArgs([&waiting]() {
            waiting.set_value();
            return WaitResult{0};
        }))
        .WillRepeatedly(Return(WaitResult{0}));

    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_);
    ASSERT_EQ(waiting.get_future().wait_for(kTimeout), std::future_status::ready);

    // when
    auto destroyed = std::async(std::launch::async, [this]() {
        sut_.reset();
    });

    // then
    EXPECT_EQ(destroyed.wait_for(kTimeout), std::future_status::ready);
}

TEST_F(OsHandlerTest, WaitReturnsStoppedOrContinuedStatus_FindTerminatedIsNotCalled)
{
    RecordProperty(
        "Description",
        "When waitpid reports a stopped or continued child, OsHandler must not treat the process as terminated.");

    // given
    StrictMock<MockComponent> callback;
    process_map_.insertIfNotTerminated(6000, &callback);

    constexpr int32_t kStoppedStatus = 0x7f | (SIGSTOP << 8);
    constexpr int32_t kContinuedStatus = 0xffff;
    std::promise<void> collected;
    EXPECT_CALL(*sys_wait_mock_, waitpid(_, _, _))
        .WillOnce(terminatedChild(6000, kStoppedStatus))
        .WillOnce(terminatedChild(6000, kContinuedStatus))
        .WillOnce(InvokeWithoutArgs([&collected]() {
            collected.set_value();
            return noChildren();
        }))
        .WillRepeatedly(Return(noChildren()));

    // when
    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_);
    ASSERT_EQ(collected.get_future().wait_for(kTimeout), std::future_status::ready);
    sut_.reset();

    // then — StrictMock ensures terminated() was never called
}

TEST_F(OsHandlerTest, SigchldAction_IsSetAndRestored)
{
    RecordProperty(
        "Description",
        "OsHandler makes sure that SIGCHLD is not ignored, so that terminated child processes are not reaped "
        "automatically, and restores the previous action on destruction.");

    // given
    auto signal = std::make_unique<NiceMock<score::os::SignalMock>>();
    struct sigaction previous_action{};
    previous_action.sa_handler = SIG_IGN;
    {
        InSequence sequence;
        EXPECT_CALL(*signal, SigAction(SIGCHLD, Truly(isCollectingAction), _))
            .WillOnce(DoAll(SetArgReferee<2>(previous_action), Return(SigResult{0})));
        EXPECT_CALL(*signal, SigAction(SIGCHLD, Truly(isIgnoringAction), _)).WillOnce(Return(SigResult{0}));
    }
    // The thread falls back to collecting periodically, it cannot wait for a mocked signal.
    ON_CALL(*signal, SigWait(_, _))
        .WillByDefault(Return(score::cpp::unexpected(score::os::Error::createFromErrno(EINVAL))));
    EXPECT_CALL(*sys_wait_mock_, waitpid(_, _, _)).WillRepeatedly(Return(noChildren()));

    // when
    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_, std::move(signal));
    sut_.reset();
}

TEST_F(OsHandlerTest, WaitingForSigchldFails_CollectsTerminatedChildrenPeriodically)
{
    RecordProperty(
        "Description",
        "If waiting for SIGCHLD fails, OsHandler still collects terminated child processes, periodically, and can "
        "still be stopped.");

    // given
    process_map_.insertIfNotTerminated(7000, &component_);
    std::promise<void> reported;
    EXPECT_CALL(ccontroller_, terminated(_, _, 3)).WillOnce(InvokeWithoutArgs([&reported]() {
        reported.set_value();
    }));

    auto signal = std::make_unique<NiceMock<score::os::SignalMock>>();
    ON_CALL(*signal, SigEmptySet(_)).WillByDefault(Return(SigResult{0}));
    ON_CALL(*signal, SigAddSet(_, _)).WillByDefault(Return(SigResult{0}));
    ON_CALL(*signal, PthreadSigMask(_, _)).WillByDefault(Return(SigResult{0}));
    ON_CALL(*signal, SigAction(_, _, _)).WillByDefault(Return(SigResult{0}));
    EXPECT_CALL(*signal, SigWait(_, _))
        .WillOnce(Return(score::cpp::unexpected(score::os::Error::createFromErrno(EINVAL))));

    // No child has terminated at the first collection, one at the second, which follows the failed wait.
    EXPECT_CALL(*sys_wait_mock_, waitpid(_, _, _))
        .WillOnce(Return(WaitResult{0}))
        .WillOnce(terminatedChild(7000, 3))
        .WillRepeatedly(Return(noChildren()));

    // when
    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_, std::move(signal));

    // then
    EXPECT_EQ(reported.get_future().wait_for(kTimeout), std::future_status::ready);
    auto destroyed = std::async(std::launch::async, [this]() {
        sut_.reset();
    });
    EXPECT_EQ(destroyed.wait_for(kTimeout), std::future_status::ready);
}

TEST_F(OsHandlerTest, WaitingForSigchldReturnsErrorNumber_CollectsTerminatedChildrenPeriodically)
{
    RecordProperty(
        "Description",
        "sigwait() returns the error number instead of -1, which the OSAL passes on as a value. If waiting for "
        "SIGCHLD fails in this way, OsHandler collects terminated child processes periodically instead.");

    // given
    process_map_.insertIfNotTerminated(7000, &component_);
    std::promise<void> reported;
    EXPECT_CALL(ccontroller_, terminated(_, _, 3)).WillOnce(InvokeWithoutArgs([&reported]() {
        reported.set_value();
    }));

    auto signal = std::make_unique<NiceMock<score::os::SignalMock>>();
    ON_CALL(*signal, SigEmptySet(_)).WillByDefault(Return(SigResult{0}));
    ON_CALL(*signal, SigAddSet(_, _)).WillByDefault(Return(SigResult{0}));
    ON_CALL(*signal, PthreadSigMask(_, _)).WillByDefault(Return(SigResult{0}));
    ON_CALL(*signal, SigAction(_, _, _)).WillByDefault(Return(SigResult{0}));
    EXPECT_CALL(*signal, SigWait(_, _)).WillOnce(Return(SigResult{EINVAL}));

    // No child has terminated at the first collection, one at the second, which follows the failed wait.
    EXPECT_CALL(*sys_wait_mock_, waitpid(_, _, _))
        .WillOnce(Return(WaitResult{0}))
        .WillOnce(terminatedChild(7000, 3))
        .WillRepeatedly(Return(noChildren()));

    // when
    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_, std::move(signal));

    // then
    EXPECT_EQ(reported.get_future().wait_for(kTimeout), std::future_status::ready);
}

TEST_F(OsHandlerTest, BlockingSigchldReturnsErrorNumber_DoesNotWaitForSigchld)
{
    RecordProperty(
        "Description",
        "pthread_sigmask() returns the error number instead of -1, which the OSAL passes on as a value. If blocking "
        "SIGCHLD fails in this way, OsHandler does not wait for SIGCHLD, but collects terminated child processes "
        "periodically.");

    // given
    process_map_.insertIfNotTerminated(7000, &component_);
    std::promise<void> reported;
    EXPECT_CALL(ccontroller_, terminated(_, _, 3)).WillOnce(InvokeWithoutArgs([&reported]() {
        reported.set_value();
    }));

    auto signal = std::make_unique<NiceMock<score::os::SignalMock>>();
    ON_CALL(*signal, SigEmptySet(_)).WillByDefault(Return(SigResult{0}));
    ON_CALL(*signal, SigAddSet(_, _)).WillByDefault(Return(SigResult{0}));
    ON_CALL(*signal, SigAction(_, _, _)).WillByDefault(Return(SigResult{0}));
    EXPECT_CALL(*signal, PthreadSigMask(SIG_BLOCK, _)).WillOnce(Return(SigResult{EINVAL}));
    EXPECT_CALL(*signal, SigWait(_, _)).Times(0);

    EXPECT_CALL(*sys_wait_mock_, waitpid(_, _, _))
        .WillOnce(Return(WaitResult{0}))
        .WillOnce(terminatedChild(7000, 3))
        .WillRepeatedly(Return(noChildren()));

    // when
    sut_ = std::make_unique<OsHandler>(process_map_, *sys_wait_mock_, std::move(signal));

    // then
    EXPECT_EQ(reported.get_future().wait_for(kTimeout), std::future_status::ready);
}

TEST_F(OsHandlerTest, SettingSigchldActionFails_ReportsCriticalError)
{
    RecordProperty(
        "Description",
        "If OsHandler cannot set the action for SIGCHLD, which may be ignored, it reports a critical error, because "
        "terminated child processes could then be reaped automatically and never reported.");

    EXPECT_DEATH(
        {
            score::mw::lifecycle::watchdog::MockCriticalError critical_error;
            EXPECT_CALL(
                critical_error, onCriticalError(score::mw::lifecycle::watchdog::CriticalErrorType::kGeneralError, _));

            auto signal = std::make_unique<NiceMock<score::os::SignalMock>>();
            ON_CALL(*signal, SigAction(_, _, _))
                .WillByDefault(Return(score::cpp::unexpected(score::os::Error::createFromErrno(EINVAL))));
            OsHandler os_handler(process_map_, *sys_wait_mock_, std::move(signal));
        },
        "onCriticalError\\(GeneralError\\)");
}

}  // namespace
