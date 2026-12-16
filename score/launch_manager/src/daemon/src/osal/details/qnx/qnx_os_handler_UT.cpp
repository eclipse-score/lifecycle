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

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <sys/neutrino.h>
#include <sys/procmgr.h>
#include <sys/wait.h>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

#include "score/mw/launch_manager/osal/details/qnx/qnx_os_handler.hpp"

#include "score/mw/launch_manager/osal/mock_process_termination_listener.hpp"
#include "score/mw/launch_manager/watchdog/mock_critical_error.hpp"
#include "score/os/mocklib/qnx/mock_channel.h"
#include "score/os/mocklib/qnx/mock_procmgr.h"
#include "score/os/mocklib/qnx/neutrino_qnx_mock.h"
#include "score/os/mocklib/sys_wait_mock.h"

using namespace testing;
using namespace score::mw::lifecycle::internal::osal;

namespace
{

constexpr std::int32_t kChannelId{5};
constexpr std::int32_t kConnectionId{7};
constexpr std::int32_t kNotificationId{9};
constexpr std::int32_t kDeathPulseCode{_PULSE_CODE_MINAVAIL};
constexpr std::int32_t kStopPulseCode{_PULSE_CODE_MINAVAIL + 1};
constexpr ProcessID kPid{1234};

/// @brief Stands in for the channel of the QnxOsHandler: MsgReceivePulse() blocks until an entry is pushed.
class PulseQueue
{
  public:
    struct Entry
    {
        std::int32_t error;  // errno to fail MsgReceivePulse() with, 0 to deliver the pulse
        std::int32_t code;
        std::int32_t value;
    };

    void pushPulse(std::int32_t code, std::int32_t value)
    {
        push({0, code, value});
    }

    void pushError(std::int32_t error)
    {
        push({error, 0, 0});
    }

    /// @brief Makes all current and future receives fail, like a destroyed channel.
    void close()
    {
        std::lock_guard<std::mutex> lock{mutex_};
        closed_ = true;
        cv_.notify_all();
    }

    score::cpp::expected<std::int32_t, score::os::Error> receive(void* pulse_buffer)
    {
        std::unique_lock<std::mutex> lock{mutex_};
        cv_.wait(lock, [this]() {
            return closed_ || !entries_.empty();
        });
        if (entries_.empty())
        {
            return score::cpp::make_unexpected(score::os::Error::createFromErrno(EINVAL));
        }
        const Entry entry = entries_.front();
        entries_.pop_front();
        if (entry.error != 0)
        {
            return score::cpp::make_unexpected(score::os::Error::createFromErrno(entry.error));
        }
        auto* const pulse = static_cast<_pulse*>(pulse_buffer);
        pulse->code = static_cast<std::int8_t>(entry.code);
        pulse->value.sival_int = entry.value;
        return 0;
    }

  private:
    void push(const Entry& entry)
    {
        std::lock_guard<std::mutex> lock{mutex_};
        entries_.push_back(entry);
        cv_.notify_all();
    }

    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Entry> entries_;
    bool closed_{false};
};

class QnxOsHandlerTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "interface-test");
        RecordProperty("DerivationTechnique", "explorative-testing");

        ON_CALL(neutrino_, ChannelCreate(_)).WillByDefault(Return(kChannelId));
        ON_CALL(neutrino_, ChannelDestroy(_)).WillByDefault(Return(0));
        ON_CALL(channel_, ConnectAttach(_, _, _, _, _)).WillByDefault(Return(kConnectionId));
        ON_CALL(channel_, ConnectDetach(_)).WillByDefault(Return(score::cpp::expected_blank<score::os::Error>{}));
        ON_CALL(channel_, MsgRegisterEvent(_, _)).WillByDefault(Return(score::cpp::expected_blank<score::os::Error>{}));
        ON_CALL(channel_, MsgUnregisterEvent(_)).WillByDefault(Return(score::cpp::expected_blank<score::os::Error>{}));
        ON_CALL(procmgr_, procmgr_event_notify_add(_, _)).WillByDefault(Return(kNotificationId));
        ON_CALL(procmgr_, procmgr_event_notify_delete(_))
            .WillByDefault(Return(score::cpp::expected_blank<score::os::Error>{}));
        ON_CALL(channel_, MsgReceivePulse(_, _, _, _))
            .WillByDefault([this](std::int32_t, void* pulse, std::size_t, _msg_info*) {
                return pulses_.receive(pulse);
            });
        ON_CALL(channel_, MsgSendPulse(_, _, _, _))
            .WillByDefault([this](std::int32_t, std::int32_t, std::int32_t code, std::int32_t value) {
                pulses_.pushPulse(code, value);
                return score::cpp::expected_blank<score::os::Error>{};
            });
    }

    std::unique_ptr<QnxOsHandler> create()
    {
        return QnxOsHandler::create(listener_, QnxOsHandler::OS{sys_wait_, neutrino_, channel_, procmgr_});
    }

    /// @brief Lets waitpid() for @p pid report that it terminated with @p status.
    void expectReaped(ProcessID pid, std::int32_t status)
    {
        EXPECT_CALL(sys_wait_, waitpid(pid, _, WNOHANG))
            .WillOnce([status](pid_t reaped, std::int32_t* stat_loc, std::int32_t) {
                *stat_loc = status;
                return score::cpp::expected<pid_t, score::os::Error>{reaped};
            });
    }

    PulseQueue pulses_;
    StrictMock<MockProcessTerminationListener> listener_;
    NiceMock<score::os::SysWaitMock> sys_wait_;
    NiceMock<score::os::qnx::NeutrinoMock> neutrino_;
    NiceMock<score::os::MockChannel> channel_;
    NiceMock<score::os::MockProcMgr> procmgr_;
};

TEST_F(QnxOsHandlerTest, Create_SubscribesToProcessDeathAndReleasesEverythingOnDestruction)
{
    RecordProperty(
        "Description",
        "create() subscribes to the process death notifications with an updateable pulse on a private channel. "
        "Destruction stops the thread and releases all resources in reverse order.");

    // given
    sigevent registered_event{};
    EXPECT_CALL(neutrino_, ChannelCreate(score::os::qnx::Neutrino::ChannelFlag::kPrivate));
    EXPECT_CALL(channel_, ConnectAttach(0U, 0, kChannelId, _NTO_SIDE_CHANNEL, 0));
    EXPECT_CALL(channel_, MsgRegisterEvent(_, SYSMGR_COID));
    EXPECT_CALL(procmgr_, procmgr_event_notify_add(PROCMGR_EVENT_PROCESS_DEATH, _))
        .WillOnce([&registered_event](std::uint32_t, const sigevent* event) {
            registered_event = *event;
            return score::cpp::expected<std::int32_t, score::os::Error>{kNotificationId};
        });

    // when
    auto sut = create();

    // then
    ASSERT_NE(sut, nullptr);
    EXPECT_EQ(SIGEV_GET_TYPE(&registered_event), SIGEV_PULSE);
    EXPECT_EQ(registered_event.sigev_coid, kConnectionId);
    EXPECT_EQ(registered_event.sigev_code, kDeathPulseCode);
    EXPECT_NE(registered_event.sigev_notify & SIGEV_FLAG_UPDATEABLE, 0);

    // and when
    {
        InSequence sequence;
        EXPECT_CALL(channel_, MsgSendPulse(kConnectionId, _, kStopPulseCode, _));
        EXPECT_CALL(procmgr_, procmgr_event_notify_delete(kNotificationId));
        EXPECT_CALL(channel_, MsgUnregisterEvent(_));
        EXPECT_CALL(channel_, ConnectDetach(kConnectionId));
        EXPECT_CALL(neutrino_, ChannelDestroy(kChannelId));
    }
    sut.reset();
}

TEST_F(QnxOsHandlerTest, ChannelCreateFails_ReturnsNullptr)
{
    RecordProperty("Description", "If ChannelCreate fails, create() returns nullptr and releases nothing.");

    // given
    EXPECT_CALL(neutrino_, ChannelCreate(_))
        .WillOnce(Return(score::cpp::make_unexpected(score::os::Error::createFromErrno(EAGAIN))));
    EXPECT_CALL(channel_, ConnectAttach(_, _, _, _, _)).Times(0);
    EXPECT_CALL(neutrino_, ChannelDestroy(_)).Times(0);

    // when / then
    EXPECT_EQ(create(), nullptr);
}

TEST_F(QnxOsHandlerTest, ConnectAttachFails_ReturnsNullptrAndDestroysChannel)
{
    RecordProperty("Description", "If ConnectAttach fails, create() returns nullptr and destroys the channel.");

    // given
    EXPECT_CALL(channel_, ConnectAttach(_, _, _, _, _))
        .WillOnce(Return(score::cpp::make_unexpected(score::os::Error::createFromErrno(EAGAIN))));
    EXPECT_CALL(channel_, MsgRegisterEvent(_, _)).Times(0);
    EXPECT_CALL(channel_, ConnectDetach(_)).Times(0);
    EXPECT_CALL(neutrino_, ChannelDestroy(kChannelId));

    // when / then
    EXPECT_EQ(create(), nullptr);
}

TEST_F(QnxOsHandlerTest, MsgRegisterEventFails_ReturnsNullptrAndReleasesConnectionAndChannel)
{
    RecordProperty(
        "Description",
        "If MsgRegisterEvent fails, create() returns nullptr and releases the connection and the channel.");

    // given
    EXPECT_CALL(channel_, MsgRegisterEvent(_, _))
        .WillOnce(Return(score::cpp::make_unexpected(score::os::Error::createFromErrno(EINVAL))));
    EXPECT_CALL(procmgr_, procmgr_event_notify_add(_, _)).Times(0);
    EXPECT_CALL(channel_, MsgUnregisterEvent(_)).Times(0);
    EXPECT_CALL(channel_, ConnectDetach(kConnectionId));
    EXPECT_CALL(neutrino_, ChannelDestroy(kChannelId));

    // when / then
    EXPECT_EQ(create(), nullptr);
}

TEST_F(QnxOsHandlerTest, ProcmgrEventNotifyAddFails_ReturnsNullptrAndReleasesEverythingSetUp)
{
    RecordProperty(
        "Description",
        "If procmgr_event_notify_add fails, create() returns nullptr, does not start the thread and "
        "releases the registered event, the connection and the channel.");

    // given
    EXPECT_CALL(procmgr_, procmgr_event_notify_add(_, _))
        .WillOnce(Return(score::cpp::make_unexpected(score::os::Error::createFromErrno(EPERM))));
    EXPECT_CALL(channel_, MsgReceivePulse(_, _, _, _)).Times(0);
    EXPECT_CALL(channel_, MsgSendPulse(_, _, _, _)).Times(0);
    EXPECT_CALL(procmgr_, procmgr_event_notify_delete(_)).Times(0);
    EXPECT_CALL(channel_, MsgUnregisterEvent(_));
    EXPECT_CALL(channel_, ConnectDetach(kConnectionId));
    EXPECT_CALL(neutrino_, ChannelDestroy(kChannelId));

    // when / then
    EXPECT_EQ(create(), nullptr);
}

TEST_F(QnxOsHandlerTest, DeathOfChild_ListenerIsNotifiedWithWaitStatus)
{
    RecordProperty(
        "Description",
        "On the death notification of a child, it is reaped with waitpid(WNOHANG) and reported to the "
        "listener.");

    // given
    constexpr std::int32_t kStatus{42 << 8};
    expectReaped(kPid, kStatus);
    EXPECT_CALL(listener_, onProcessTerminated(kPid, kStatus));
    auto sut = create();
    ASSERT_NE(sut, nullptr);

    // when
    pulses_.pushPulse(kDeathPulseCode, kPid);
    sut.reset();  // the stop pulse is handled after the death pulse
}

TEST_F(QnxOsHandlerTest, DeathOfKilledChild_ListenerIsNotifiedWithWaitStatus)
{
    RecordProperty("Description", "A child killed by a signal is reported to the listener with its wait status.");

    // given
    constexpr std::int32_t kStatus{SIGKILL};
    expectReaped(kPid, kStatus);
    EXPECT_CALL(listener_, onProcessTerminated(kPid, kStatus));
    auto sut = create();
    ASSERT_NE(sut, nullptr);

    // when
    pulses_.pushPulse(kDeathPulseCode, kPid);
    sut.reset();
}

TEST_F(QnxOsHandlerTest, DeathOfNonChild_ListenerIsNotNotified)
{
    RecordProperty(
        "Description",
        "The death notification of a process that is not a child (waitpid fails with ECHILD) is ignored.");

    // given
    EXPECT_CALL(sys_wait_, waitpid(kPid, _, WNOHANG))
        .WillOnce(Return(score::cpp::make_unexpected(score::os::Error::createFromErrno(ECHILD))));
    auto sut = create();
    ASSERT_NE(sut, nullptr);

    // when
    pulses_.pushPulse(kDeathPulseCode, kPid);
    sut.reset();

    // then — StrictMock ensures onProcessTerminated() was never called
}

TEST_F(QnxOsHandlerTest, WaitpidFailsWithOtherError_ListenerIsNotNotified)
{
    RecordProperty("Description", "If waitpid fails with an error other than ECHILD, nothing is reported.");

    // given
    EXPECT_CALL(sys_wait_, waitpid(kPid, _, WNOHANG))
        .WillOnce(Return(score::cpp::make_unexpected(score::os::Error::createFromErrno(EINVAL))));
    auto sut = create();
    ASSERT_NE(sut, nullptr);

    // when
    pulses_.pushPulse(kDeathPulseCode, kPid);
    sut.reset();

    // then — StrictMock ensures onProcessTerminated() was never called
}

TEST_F(QnxOsHandlerTest, WaitpidInterrupted_IsRetriedAndListenerIsNotified)
{
    RecordProperty(
        "Description",
        "If waitpid is interrupted by a signal (EINTR), it is retried and the child is reported to the "
        "listener.");

    // given
    constexpr std::int32_t kStatus{42 << 8};
    EXPECT_CALL(sys_wait_, waitpid(kPid, _, WNOHANG))
        .WillOnce(Return(score::cpp::make_unexpected(score::os::Error::createFromErrno(EINTR))))
        .WillOnce(Return(score::cpp::make_unexpected(score::os::Error::createFromErrno(EINTR))))
        .WillOnce([](pid_t reaped, std::int32_t* stat_loc, std::int32_t) {
            *stat_loc = kStatus;
            return score::cpp::expected<pid_t, score::os::Error>{reaped};
        });
    EXPECT_CALL(listener_, onProcessTerminated(kPid, kStatus));
    auto sut = create();
    ASSERT_NE(sut, nullptr);

    // when
    pulses_.pushPulse(kDeathPulseCode, kPid);
    sut.reset();
}

TEST_F(QnxOsHandlerTest, ChildNotTerminatedDespiteDeathNotification_ListenerIsNotNotified)
{
    RecordProperty(
        "Description",
        "If waitpid(WNOHANG) reports that the child has not terminated, nothing is reported. A running "
        "process must never be reported as terminated.");

    // given
    EXPECT_CALL(sys_wait_, waitpid(kPid, _, WNOHANG))
        .WillOnce(Return(score::cpp::expected<pid_t, score::os::Error>{0}));
    auto sut = create();
    ASSERT_NE(sut, nullptr);

    // when
    pulses_.pushPulse(kDeathPulseCode, kPid);
    sut.reset();

    // then — StrictMock ensures onProcessTerminated() was never called
}

TEST_F(QnxOsHandlerTest, NoDeathNotification_NoProcessIsReaped)
{
    RecordProperty(
        "Description",
        "Without a death notification, waitpid is never called, so a process that detached with "
        "procmgr_daemon() and is still running is not reported as terminated.");

    // given
    EXPECT_CALL(sys_wait_, wait(_)).Times(0);
    EXPECT_CALL(sys_wait_, waitpid(_, _, _)).Times(0);
    auto sut = create();
    ASSERT_NE(sut, nullptr);

    // when
    sut.reset();
}

TEST_F(QnxOsHandlerTest, UnknownPulseCode_IsIgnored)
{
    RecordProperty("Description", "Pulses with an unknown code are ignored and the thread keeps running.");

    // given
    constexpr std::int32_t kStatus{0};
    expectReaped(kPid, kStatus);
    EXPECT_CALL(listener_, onProcessTerminated(kPid, kStatus));
    auto sut = create();
    ASSERT_NE(sut, nullptr);

    // when
    pulses_.pushPulse(kStopPulseCode + 1, kPid);
    pulses_.pushPulse(kDeathPulseCode, kPid);
    sut.reset();
}

TEST_F(QnxOsHandlerTest, ReceiveInterrupted_ThreadKeepsReceiving)
{
    RecordProperty("Description", "If MsgReceivePulse is interrupted by a signal, the thread keeps receiving.");

    // given
    constexpr std::int32_t kStatus{0};
    expectReaped(kPid, kStatus);
    EXPECT_CALL(listener_, onProcessTerminated(kPid, kStatus));
    auto sut = create();
    ASSERT_NE(sut, nullptr);

    // when
    pulses_.pushError(EINTR);
    pulses_.pushPulse(kDeathPulseCode, kPid);
    sut.reset();
}

TEST_F(QnxOsHandlerTest, ReceiveFails_CriticalErrorIsReported)
{
    RecordProperty(
        "Description",
        "If MsgReceivePulse fails with an error other than EINTR, process terminations can no longer be detected, "
        "so the thread reports a critical error to the watchdog.");

    // onCriticalError() does not return (the mock aborts as well), so the failure is checked in a death test.
    EXPECT_DEATH(
        {
            // given
            score::mw::lifecycle::watchdog::MockCriticalError critical_error;
            EXPECT_CALL(
                critical_error, onCriticalError(score::mw::lifecycle::watchdog::CriticalErrorType::kOsError, _));
            auto sut = create();
            ASSERT_NE(sut, nullptr);

            // when
            pulses_.pushError(EFAULT);

            // then: the thread aborts the process. Wait for it; never reached.
            while (true)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds{10});
            }
        },
        "onCriticalError\\(OsError\\)");
}

TEST_F(QnxOsHandlerTest, StopPulseCannotBeSent_ChannelIsDestroyedToEndThread)
{
    RecordProperty(
        "Description",
        "If the stop pulse cannot be sent, the destructor destroys the channel, which ends the thread, "
        "and does not destroy it a second time. The resulting receive failure is not a critical error.");

    // given
    auto sut = create();
    ASSERT_NE(sut, nullptr);

    EXPECT_CALL(channel_, MsgSendPulse(_, _, _, _))
        .WillOnce(Return(score::cpp::make_unexpected(score::os::Error::createFromErrno(EAGAIN))));
    EXPECT_CALL(neutrino_, ChannelDestroy(kChannelId)).WillOnce([this](std::int32_t) {
        pulses_.close();
        return score::cpp::expected<std::int32_t, score::os::Error>{0};
    });
    EXPECT_CALL(procmgr_, procmgr_event_notify_delete(kNotificationId));
    EXPECT_CALL(channel_, MsgUnregisterEvent(_));
    EXPECT_CALL(channel_, ConnectDetach(kConnectionId));

    // when
    sut.reset();
}

}  // namespace
