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

#include "score/mw/launch_manager/signal_handler/signal_handler.hpp"

#include "score/mw/launch_manager/process_group_manager/details/component_event.hpp"
#include "score/mw/launch_manager/process_group_manager/details/mock_component_event_queue.hpp"
#include "score/mw/launch_manager/watchdog/critical_error.hpp"
#include "score/mw/launch_manager/watchdog/mock_critical_error.hpp"
#include "score/os/utils/mocklib/signalmock.h"
#include "score/os/utils/signal_impl.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <pthread.h>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <future>
#include <memory>
#include <thread>
#include <variant>

using namespace testing;

namespace score::mw::lifecycle::internal
{
namespace
{

using SigResult = score::cpp::expected<std::int32_t, score::os::Error>;

constexpr std::chrono::seconds kTimeout{5};

class SignalHandlerTest : public Test
{
  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "unit-test");
        RecordProperty("DerivationTechnique", "explorative-testing");
    }

    /// @brief Creates a signal mock that builds the signal set and sends the stop signal successfully.
    static std::unique_ptr<NiceMock<score::os::SignalMock>> createSignalMock()
    {
        auto signal = std::make_unique<NiceMock<score::os::SignalMock>>();
        ON_CALL(*signal, SigFillSet(_)).WillByDefault(Return(SigResult{0}));
        ON_CALL(*signal, SigEmptySet(_)).WillByDefault(Return(SigResult{0}));
        ON_CALL(*signal, SigAddSet(_, _)).WillByDefault(Return(SigResult{0}));
        ON_CALL(*signal, SendSelfSigterm()).WillByDefault(Return(SigResult{0}));
        return signal;
    }

    StrictMock<MockComponentEventQueue> event_queue_{};
};

/// @brief Matches a ShutdownRequested event.
MATCHER(IsShutdownRequested, "")
{
    return std::holds_alternative<ShutdownRequested>(arg);
}

TEST_F(SignalHandlerTest, BlockSignalsBlocksAllButFaultSignals)
{
    RecordProperty(
        "Description", "All signals are blocked in the calling thread, except the signals raised by a fault.");

    // Runs on a separate thread, so that the signal mask of the test thread is not changed.
    std::thread thread([]() {
        const score::os::SignalImpl signal{};
        ASSERT_TRUE(SignalHandler::blockSignals(signal));

        sigset_t blocked{};
        ASSERT_EQ(pthread_sigmask(SIG_BLOCK, nullptr, &blocked), 0);
        for (const int signal_number :
             {SIGTERM, SIGINT, SIGHUP, SIGQUIT, SIGUSR1, SIGUSR2, SIGPIPE, SIGALRM, SIGCHLD, SIGRTMIN, SIGRTMAX})
        {
            EXPECT_EQ(sigismember(&blocked, signal_number), 1) << "Signal " << signal_number << " is not blocked";
        }
        for (const int fault_signal : {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGTRAP})
        {
            EXPECT_EQ(sigismember(&blocked, fault_signal), 0) << "Signal " << fault_signal << " is blocked";
        }
    });
    thread.join();
}

TEST_F(SignalHandlerTest, BlockSignalsReturnsFalseWhenTheSignalsCannotBeBlocked)
{
    RecordProperty("Description", "A failure to block the signals is reported to the caller.");
    auto signal = createSignalMock();
    EXPECT_CALL(*signal, PthreadSigMask(SIG_BLOCK, _))
        .WillOnce(Return(score::cpp::unexpected(score::os::Error::createFromErrno(EINVAL))));

    EXPECT_FALSE(SignalHandler::blockSignals(*signal));
}

TEST_F(SignalHandlerTest, BlockSignalsReturnsFalseWhenTheFaultSignalsCannotBeUnblocked)
{
    RecordProperty("Description", "A failure to unblock the signals raised by a fault is reported to the caller.");
    auto signal = createSignalMock();
    EXPECT_CALL(*signal, PthreadSigMask(SIG_BLOCK, _)).WillOnce(Return(SigResult{0}));
    EXPECT_CALL(*signal, PthreadSigMask(SIG_UNBLOCK, _))
        .WillOnce(Return(score::cpp::unexpected(score::os::Error::createFromErrno(EINVAL))));

    EXPECT_FALSE(SignalHandler::blockSignals(*signal));
}

TEST_F(SignalHandlerTest, BlockSignalsReturnsFalseWhenPthreadSigMaskReturnsAnErrorNumber)
{
    RecordProperty("Description", "An error number returned by pthread_sigmask() as a value is reported as failure.");
    auto signal = createSignalMock();
    EXPECT_CALL(*signal, PthreadSigMask(SIG_BLOCK, _)).WillOnce(Return(SigResult{EINVAL}));

    EXPECT_FALSE(SignalHandler::blockSignals(*signal));
}

class SignalHandlerShutdownSignalTest : public SignalHandlerTest, public WithParamInterface<std::int32_t>
{
};

TEST_P(SignalHandlerShutdownSignalTest, GivenShutdownSignal_ExpectShutdownRequestedOnce)
{
    RecordProperty("Description", "SIGTERM and SIGINT request the shutdown once, then the signal handler thread ends.");

    // Given
    const std::int32_t received_signal = GetParam();
    auto signal = createSignalMock();
    EXPECT_CALL(*signal, SigWait(_, _)).WillOnce(DoAll(SetArgReferee<1>(received_signal), Return(SigResult{0})));

    std::promise<void> shutdown_requested;
    auto shutdown_requested_future = shutdown_requested.get_future();

    // Expected
    EXPECT_CALL(event_queue_, push(IsShutdownRequested())).WillOnce([&shutdown_requested](ComponentEvent&&) {
        shutdown_requested.set_value();
        return true;
    });

    {
        // When
        SignalHandler signal_handler{event_queue_, std::move(signal)};

        // Then
        ASSERT_EQ(shutdown_requested_future.wait_for(kTimeout), std::future_status::ready);
    }
}

INSTANTIATE_TEST_SUITE_P(ShutdownSignals, SignalHandlerShutdownSignalTest, Values(SIGTERM, SIGINT));

TEST_F(SignalHandlerTest, GivenNoSignal_ExpectNoShutdownRequested_WhenDestroyed)
{
    RecordProperty(
        "Description",
        "Destroying the signal handler stops the waiting thread with a self-sent SIGTERM, without requesting the "
        "shutdown.");

    // Given
    auto signal = createSignalMock();
    std::promise<void> waiting;
    auto waiting_future = waiting.get_future();
    std::promise<void> sigterm_sent;
    auto sigterm_sent_future = sigterm_sent.get_future().share();
    EXPECT_CALL(*signal, SigWait(_, _)).WillOnce([&waiting, sigterm_sent_future](const sigset_t&, std::int32_t& sig) {
        waiting.set_value();
        sigterm_sent_future.wait();
        sig = SIGTERM;
        return SigResult{0};
    });
    EXPECT_CALL(*signal, SendSelfSigterm()).WillOnce([&sigterm_sent]() {
        sigterm_sent.set_value();
        return SigResult{0};
    });

    // Expected
    EXPECT_CALL(event_queue_, push(_)).Times(0);

    {
        SignalHandler signal_handler{event_queue_, std::move(signal)};
        ASSERT_EQ(waiting_future.wait_for(kTimeout), std::future_status::ready);

        // When
        // The signal handler is destroyed at the end of this scope.
    }
}

/// @brief Tests in which the Launch Manager terminates. gtest runs test suites ending in "DeathTest" first.
class SignalHandlerDeathTest : public SignalHandlerTest
{
};

TEST_F(SignalHandlerDeathTest, GivenSignalSetCannotBeBuilt_ExpectCriticalError)
{
    RecordProperty(
        "Description", "A failure to build the set of handled signals is reported as a critical error of the OS.");

    EXPECT_DEATH(
        {
            // Given
            auto signal = createSignalMock();
            ON_CALL(*signal, SigEmptySet(_))
                .WillByDefault(Return(score::cpp::unexpected(score::os::Error::createFromErrno(EINVAL))));

            // Expected
            watchdog::MockCriticalError critical_error;
            EXPECT_CALL(critical_error, onCriticalError(watchdog::CriticalErrorType::kOsError, _));

            // When
            const SignalHandler signal_handler(event_queue_, std::move(signal));
            // The signal handler thread reports the error. Not destroying the signal handler before keeps the stop
            // request from ending the thread first.
            std::this_thread::sleep_for(kTimeout);
        },
        "onCriticalError\\(OsError\\)");
}

TEST_F(SignalHandlerDeathTest, GivenSigWaitFails_ExpectCriticalError)
{
    RecordProperty("Description", "A failed wait for a signal is reported as a critical error of the OS.");

    EXPECT_DEATH(
        {
            // Given
            auto signal = createSignalMock();
            ON_CALL(*signal, SigWait(_, _))
                .WillByDefault(Return(score::cpp::unexpected(score::os::Error::createFromErrno(EINVAL))));

            // Expected
            watchdog::MockCriticalError critical_error;
            EXPECT_CALL(critical_error, onCriticalError(watchdog::CriticalErrorType::kOsError, _));

            // When
            const SignalHandler signal_handler(event_queue_, std::move(signal));
            // The signal handler thread reports the error. Not destroying the signal handler before keeps the stop
            // request from ending the thread first.
            std::this_thread::sleep_for(kTimeout);
        },
        "onCriticalError\\(OsError\\)");
}

TEST_F(SignalHandlerDeathTest, GivenSigWaitReturnsAnErrorNumber_ExpectCriticalError)
{
    RecordProperty("Description", "An error number returned by sigwait() as a value is reported as a critical error.");

    EXPECT_DEATH(
        {
            // Given
            auto signal = createSignalMock();
            ON_CALL(*signal, SigWait(_, _)).WillByDefault(Return(SigResult{EINTR}));

            // Expected
            watchdog::MockCriticalError critical_error;
            EXPECT_CALL(critical_error, onCriticalError(watchdog::CriticalErrorType::kOsError, _));

            // When
            const SignalHandler signal_handler(event_queue_, std::move(signal));
            // The signal handler thread reports the error. Not destroying the signal handler before keeps the stop
            // request from ending the thread first.
            std::this_thread::sleep_for(kTimeout);
        },
        "onCriticalError\\(OsError\\)");
}

}  // namespace
}  // namespace score::mw::lifecycle::internal
