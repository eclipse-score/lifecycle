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

#include <cerrno>
#include <ctime>
#include <thread>

#include "score/mw/launch_manager/alive_monitor/details/timers/CycleTimer.hpp"
#include "score/mw/launch_manager/alive_monitor/details/timers/OsClockInterface.hpp"
#include "score/os/mocklib/semaphoremock.h"
#include "score/stop_token.hpp"

using namespace testing;
using namespace std::chrono_literals;

namespace score::mw::lifecycle::internal::saf::timers
{

class MockOsClockInterface : public OsClockInterface
{
  public:
    MOCK_METHOD(int, clockGetTime, (struct timespec * ts), (const, noexcept, override));
};

using SemResult = score::cpp::expected_blank<score::os::Error>;

/// @return The result of a sem_timedwait_monotonic() that failed with the given error number.
SemResult semError(const std::int32_t error_number)
{
    return score::cpp::make_unexpected(score::os::Error::createFromErrno(error_number));
}

class CycleTimerTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "unit-test");
    }

    score::os::MockGuard<NiceMock<score::os::SemaphoreMock>, score::os::Semaphore> semaphore_mock_;
};

class CycleTimerConstructorTest : public CycleTimerTest
{
};

TEST_F(CycleTimerConstructorTest, Constructor_WithNullInterface_InitializesSuccessfully)
{
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Verify that CycleTimer can be constructed with a null interface.");

    CycleTimer timer(nullptr);

    // No crash should occur
}

class CycleTimerInitTest : public CycleTimerTest
{
};

TEST_F(CycleTimerInitTest, Init_NullInterfaceAndValidInterval_ReturnsErrorMinusTwo)
{
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Verify that init returns -2 when interface is null and the interval is valid.");

    CycleTimer timer(nullptr);
    auto result = timer.init(10000ns);

    EXPECT_EQ(result, CycleTimer::kInitNullInterface);
}

TEST_F(CycleTimerInitTest, Init_ValidInterfaceAndZeroInterval_ReturnsErrorMinusThree)
{
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Verify that init returns -3 when interface is valid and the interval is zero.");

    MockOsClockInterface mockClock;
    CycleTimer timer(&mockClock);

    auto result = timer.init(0ns);
    EXPECT_EQ(result, CycleTimer::kInitInvalidInterval);
}

TEST_F(CycleTimerInitTest, Init_ValidInterfaceAndNegativeInterval_ReturnsErrorMinusThree)
{
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Verify that init returns -3 when interface is valid and the interval is negative.");

    MockOsClockInterface mockClock;
    CycleTimer timer(&mockClock);

    auto result = timer.init(std::chrono::nanoseconds{-1});
    EXPECT_EQ(result, CycleTimer::kInitInvalidInterval);
}

TEST_F(CycleTimerInitTest, Init_NullInterfaceAndInvalidInterval_ReturnsErrorMinusTwo)
{
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Verify that init returns -2 when interface is null and the interval is invalid; the interface check takes "
        "precedence.");
    RecordProperty(
        "Description",
        "Verify that init returns -2 when interface is null and the interval is invalid; the interface check takes "
        "precedence.");

    CycleTimer timer(nullptr);

    auto result = timer.init(0ns);
    EXPECT_EQ(result, CycleTimer::kInitNullInterface);
}

TEST_F(CycleTimerInitTest, Init_WithClockGetTimeFailure_ReturnsErrorMinusOne)
{
    RecordProperty("DerivationTechnique", "error-condition-injection");
    RecordProperty("Description", "Verify that init returns -1 when clockGetTime fails.");

    MockOsClockInterface mockClock;
    EXPECT_CALL(mockClock, clockGetTime).WillOnce(Return(-1));

    CycleTimer timer(&mockClock);
    auto result = timer.init(10000ns);

    EXPECT_EQ(result, std::chrono::nanoseconds{-1});
    EXPECT_EQ(result, std::chrono::nanoseconds{-1});
}

TEST_F(CycleTimerInitTest, Init_WithValidInterval_ReturnsInterval)
{
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Verify that init returns the configured interval on success.");

    MockOsClockInterface mockClock;
    struct timespec ts{1, 500000000};

    EXPECT_CALL(mockClock, clockGetTime).WillOnce(DoAll(SetArgPointee<0>(ts), Return(0)));

    CycleTimer timer(&mockClock);
    std::chrono::nanoseconds interval = 10000ns;
    auto result = timer.init(interval);

    EXPECT_EQ(result, interval);
    EXPECT_EQ(result, interval);
}

TEST_F(CycleTimerInitTest, Init_SemaphoreInitFails_ReturnsErrorMinusFour)
{
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "Verify that init fails if the semaphore that ends the sleep on a stop request cannot be "
        "initialized.");

    MockOsClockInterface mockClock;
    struct timespec ts{1, 500000000};
    EXPECT_CALL(mockClock, clockGetTime).WillOnce(DoAll(SetArgPointee<0>(ts), Return(0)));
    EXPECT_CALL(*semaphore_mock_, sem_init(_, 0, 0U))
        .WillOnce(Return(score::cpp::make_unexpected(score::os::Error::createFromErrno(ENOSPC))));

    CycleTimer timer(&mockClock);
    const auto result = timer.init(10000ns);

    EXPECT_EQ(result, CycleTimer::kInitSemaphoreFailed);
}

TEST_F(CycleTimerInitTest, Init_CalledTwice_InitializesSemaphoreOnce)
{
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description", "Verify that a second init sets the new interval without initializing the semaphore again.");

    MockOsClockInterface mockClock;
    struct timespec ts{1, 500000000};
    EXPECT_CALL(mockClock, clockGetTime).Times(2).WillRepeatedly(DoAll(SetArgPointee<0>(ts), Return(0)));
    EXPECT_CALL(*semaphore_mock_, sem_init(_, 0, 0U)).WillOnce(Return(SemResult{}));

    CycleTimer timer(&mockClock);

    EXPECT_EQ(timer.init(10000ns), 10000ns);
    EXPECT_EQ(timer.init(20000ns), 20000ns);
}

class CycleTimerStartTest : public CycleTimerTest
{
};

TEST_F(CycleTimerStartTest, Start_ReturnsCurrentTimestamp)
{
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Verify that start returns the current timestamp on success.");

    InSequence seq;
    MockOsClockInterface mockClock;
    struct timespec ts{10, 123456789};

    EXPECT_CALL(mockClock, clockGetTime).WillOnce(DoAll(SetArgPointee<0>(ts), Return(0)));

    CycleTimer timer(&mockClock);
    timer.init(10000ns);

    EXPECT_CALL(mockClock, clockGetTime).WillOnce(DoAll(SetArgPointee<0>(ts), Return(0)));
    auto result = timer.start();

    // 10 seconds + 123456789 nanoseconds = 10123456789 nanoseconds
    EXPECT_EQ(result.count(), 10123456789);
    EXPECT_EQ(result.count(), 10123456789);
}

TEST_F(CycleTimerStartTest, Start_WithClockGetTimeFailure_ReturnsZero)
{
    RecordProperty("DerivationTechnique", "error-condition-injection");
    RecordProperty("Description", "Verify that start returns zero when clockGetTime fails.");

    InSequence seq;
    MockOsClockInterface mockClock;
    struct timespec ts{0, 0};

    EXPECT_CALL(mockClock, clockGetTime).WillOnce(DoAll(SetArgPointee<0>(ts), Return(0)));

    CycleTimer timer(&mockClock);
    timer.init(10000ns);

    EXPECT_CALL(mockClock, clockGetTime).WillOnce(Return(-1));
    auto result = timer.start();

    EXPECT_EQ(result, 0ns);
    EXPECT_EQ(result, 0ns);
}

class CycleTimerCalcNextShotTest : public CycleTimerTest
{
};

TEST_F(CycleTimerCalcNextShotTest, CalcNextShot_AddsIntervalToDeadline)
{
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Verify that calcNextShot correctly adds the sleep interval to the deadline.");

    InSequence seq;
    MockOsClockInterface mockClock;
    struct timespec ts{10, 500000000};

    EXPECT_CALL(mockClock, clockGetTime).WillOnce(DoAll(SetArgPointee<0>(ts), Return(0)));

    CycleTimer timer(&mockClock);
    std::chrono::nanoseconds interval = 1000000000ns;  // 1 second
    timer.init(interval);

    EXPECT_CALL(mockClock, clockGetTime).WillOnce(DoAll(SetArgPointee<0>(ts), Return(0)));
    timer.start();

    struct timespec& nextShot = timer.calcNextShot();

    // Initial deadline: 10.5s, add 1.0s = 11.5s
    EXPECT_EQ(nextShot.tv_sec, 11);
    EXPECT_EQ(nextShot.tv_nsec, 500000000);
    EXPECT_EQ(nextShot.tv_sec, 11);
    EXPECT_EQ(nextShot.tv_nsec, 500000000);
}

TEST_F(CycleTimerCalcNextShotTest, CalcNextShot_HandlesNanosecondOverflow)
{
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Verify that calcNextShot correctly handles nanosecond overflow to seconds.");

    InSequence seq;
    MockOsClockInterface mockClock;
    struct timespec ts{10, 900000000};  // 10.9s

    EXPECT_CALL(mockClock, clockGetTime).WillOnce(DoAll(SetArgPointee<0>(ts), Return(0)));

    CycleTimer timer(&mockClock);
    std::chrono::nanoseconds interval = 200000000ns;  // 0.2 seconds
    timer.init(interval);

    EXPECT_CALL(mockClock, clockGetTime).WillOnce(DoAll(SetArgPointee<0>(ts), Return(0)));
    timer.start();

    struct timespec& nextShot = timer.calcNextShot();

    // 10.9s + 0.2s = 11.1s
    EXPECT_EQ(nextShot.tv_sec, 11);
    EXPECT_EQ(nextShot.tv_nsec, 100000000);
    EXPECT_EQ(nextShot.tv_sec, 11);
    EXPECT_EQ(nextShot.tv_nsec, 100000000);
}

TEST_F(CycleTimerCalcNextShotTest, CalcNextShot_MultipleOverflows)
{
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Verify that calcNextShot correctly handles multiple nanosecond overflows.");

    InSequence seq;
    MockOsClockInterface mockClock;
    struct timespec ts{10, 999999999};  // 10.999999999s

    EXPECT_CALL(mockClock, clockGetTime).WillOnce(DoAll(SetArgPointee<0>(ts), Return(0)));

    CycleTimer timer(&mockClock);
    std::chrono::nanoseconds interval = 2000000000ns;  // 2 seconds
    timer.init(interval);

    EXPECT_CALL(mockClock, clockGetTime).WillOnce(DoAll(SetArgPointee<0>(ts), Return(0)));
    timer.start();

    struct timespec& nextShot = timer.calcNextShot();

    // 10.999999999s + 2s = 12.999999999s
    EXPECT_EQ(nextShot.tv_sec, 12);
    EXPECT_EQ(nextShot.tv_nsec, 999999999);
    EXPECT_EQ(nextShot.tv_sec, 12);
    EXPECT_EQ(nextShot.tv_nsec, 999999999);
}

class CycleTimerSleepTest : public CycleTimerTest
{
  protected:
    /// @brief Starts the timer at 10 s with the given interval, so that the deadline is 10 s plus the interval.
    void startTimer(CycleTimer& timer, const std::chrono::nanoseconds interval)
    {
        EXPECT_CALL(mock_clock_, clockGetTime).WillOnce(DoAll(SetArgPointee<0>(start_), Return(0)));
        ASSERT_EQ(timer.init(interval), interval);
        EXPECT_CALL(mock_clock_, clockGetTime).WillOnce(DoAll(SetArgPointee<0>(start_), Return(0)));
        timer.start();
        timer.calcNextShot();
    }

    /// @brief Lets the next clock reading return a time before the deadline.
    void expectBeforeDeadline()
    {
        EXPECT_CALL(mock_clock_, clockGetTime).WillOnce(DoAll(SetArgPointee<0>(start_), Return(0)));
    }

    MockOsClockInterface mock_clock_;
    const struct timespec start_{10, 0};
    score::cpp::stop_source stop_source_;
    std::chrono::nanoseconds over_deadline_{0};
};

TEST_F(CycleTimerSleepTest, Sleep_WithDeadlineNotReached_SucceedsSleep)
{
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Verify that sleep waits until the deadline, measured against the monotonic clock, when no stop is "
        "requested.");

    CycleTimer timer(&mock_clock_);
    ASSERT_NO_FATAL_FAILURE(startTimer(timer, 100000ns));
    expectBeforeDeadline();

    const struct timespec expected_deadline{10, 100000};
    EXPECT_CALL(
        *semaphore_mock_,
        sem_timedwait_monotonic(
            _,
            Pointee(AllOf(
                Field(&timespec::tv_sec, expected_deadline.tv_sec),
                Field(&timespec::tv_nsec, expected_deadline.tv_nsec)))))
        .WillOnce(Return(semError(ETIMEDOUT)));

    const int result = timer.sleep(stop_source_.get_token(), over_deadline_);

    EXPECT_EQ(result, 0);
    EXPECT_EQ(over_deadline_.count(), 0);
}

TEST_F(CycleTimerSleepTest, Sleep_ClockReadFails_WaitsUntilDeadline)
{
    RecordProperty("DerivationTechnique", "error-condition-injection");
    RecordProperty(
        "Description", "Verify that sleep still waits until the deadline if the current time cannot be read.");

    CycleTimer timer(&mock_clock_);
    ASSERT_NO_FATAL_FAILURE(startTimer(timer, 100000ns));
    EXPECT_CALL(mock_clock_, clockGetTime).WillOnce(Return(-1));

    const struct timespec expected_deadline{10, 100000};
    EXPECT_CALL(
        *semaphore_mock_,
        sem_timedwait_monotonic(
            _,
            Pointee(AllOf(
                Field(&timespec::tv_sec, expected_deadline.tv_sec),
                Field(&timespec::tv_nsec, expected_deadline.tv_nsec)))))
        .WillOnce(Return(semError(ETIMEDOUT)));

    const int result = timer.sleep(stop_source_.get_token(), over_deadline_);

    EXPECT_EQ(result, 0);
    EXPECT_EQ(over_deadline_.count(), 0);
}

TEST_F(CycleTimerSleepTest, Sleep_WithDeadlineAlreadyPassed_ReturnsDeadlineAlreadyOver)
{
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Verify that sleep returns kDeadlineAlreadyOver when deadline has passed.");

    CycleTimer timer(&mock_clock_);
    ASSERT_NO_FATAL_FAILURE(startTimer(timer, 100000ns));

    // After the deadline, which is 10 s + 100000 ns
    const struct timespec after_deadline{10, 200000};
    EXPECT_CALL(mock_clock_, clockGetTime).WillOnce(DoAll(SetArgPointee<0>(after_deadline), Return(0)));
    EXPECT_CALL(*semaphore_mock_, sem_timedwait_monotonic(_, _)).Times(0);

    const int result = timer.sleep(stop_source_.get_token(), over_deadline_);

    EXPECT_EQ(result, CycleTimer::kDeadlineAlreadyOver);
    EXPECT_EQ(over_deadline_, 100000ns);
}

TEST_F(CycleTimerSleepTest, Sleep_StopAlreadyRequested_ReturnsWithoutWaiting)
{
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Verify that sleep returns right away if a stop was already requested.");

    CycleTimer timer(&mock_clock_);
    ASSERT_NO_FATAL_FAILURE(startTimer(timer, 1000000ns));
    expectBeforeDeadline();

    static_cast<void>(stop_source_.request_stop());
    EXPECT_CALL(*semaphore_mock_, sem_timedwait_monotonic(_, _)).Times(0);

    const int result = timer.sleep(stop_source_.get_token(), over_deadline_);

    EXPECT_EQ(result, EINTR);
}

TEST_F(CycleTimerSleepTest, Sleep_StopRequestedWhileSleeping_EndsSleep)
{
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Verify that a stop request during the sleep posts the semaphore, which ends the sleep before the "
        "deadline.");

    CycleTimer timer(&mock_clock_);
    ASSERT_NO_FATAL_FAILURE(startTimer(timer, 1000000ns));
    expectBeforeDeadline();

    EXPECT_CALL(*semaphore_mock_, sem_post(_)).Times(1);
    EXPECT_CALL(*semaphore_mock_, sem_timedwait_monotonic(_, _)).WillOnce(InvokeWithoutArgs([this]() {
        static_cast<void>(stop_source_.request_stop());
        return SemResult{};
    }));

    const int result = timer.sleep(stop_source_.get_token(), over_deadline_);

    EXPECT_EQ(result, EINTR);
}

TEST_F(CycleTimerSleepTest, Sleep_InterruptedBySignal_SleepsUntilDeadline)
{
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "Verify that a sleep interrupted by a signal waits again for the same deadline if no stop is "
        "requested.");

    CycleTimer timer(&mock_clock_);
    ASSERT_NO_FATAL_FAILURE(startTimer(timer, 1000000ns));
    expectBeforeDeadline();

    EXPECT_CALL(*semaphore_mock_, sem_timedwait_monotonic(_, _))
        .WillOnce(Return(semError(EINTR)))
        .WillOnce(Return(semError(ETIMEDOUT)));

    const int result = timer.sleep(stop_source_.get_token(), over_deadline_);

    EXPECT_EQ(result, 0);
}

TEST_F(CycleTimerSleepTest, Sleep_WaitFails_ReturnsErrorNumber)
{
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Verify that sleep returns the error number if waiting on the semaphore fails.");

    CycleTimer timer(&mock_clock_);
    ASSERT_NO_FATAL_FAILURE(startTimer(timer, 1000000ns));
    expectBeforeDeadline();

    EXPECT_CALL(*semaphore_mock_, sem_timedwait_monotonic(_, _)).WillOnce(Return(semError(EINVAL)));

    const int result = timer.sleep(stop_source_.get_token(), over_deadline_);

    EXPECT_EQ(result, EINVAL);
}

}  // namespace score::mw::lifecycle::internal::saf::timers
