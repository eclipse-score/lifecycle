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
#include "score/mw/launch_manager/alive_monitor/details/timers/CycleTimer.hpp"
#include "score/mw/launch_manager/alive_monitor/details/timers/TimeConversion.hpp"
#include "score/os/errno.h"
#include "score/os/semaphore.h"
#include <score/stop_token.hpp>
#include <errno.h>

namespace score::mw::lifecycle::internal::saf::timers
{
constexpr int CycleTimer::kDeadlineAlreadyOver;

CycleTimer::CycleTimer(const score::mw::lifecycle::internal::saf::timers::OsClockInterface* f_osInterface) noexcept
    : os_interface_{f_osInterface}, sleep_interval_ns_{0}, deadline_{}
{
    static_cast<void>(0U);
}

CycleTimer::~CycleTimer() noexcept
{
    if (wake_up_initialized_)
    {
        // score::os::Semaphore does not provide a wrapper for sem_destroy
        static_cast<void>(::sem_destroy(&wake_up_));
    }
}

std::chrono::nanoseconds CycleTimer::init(std::chrono::nanoseconds f_sleepIntervalNs) noexcept
{
    if (nullptr == os_interface_)
    {
        sleep_interval_ns_ = kInitNullInterface;
        return sleep_interval_ns_;
    }

    // check for invalid cycle time
    if (f_sleepIntervalNs.count() <= 0)
    {
        sleep_interval_ns_ = kInitInvalidInterval;
        return sleep_interval_ns_;
    }

    // get an initial time stamp on initialization to check whether the clock is working
    struct timespec tmp = {};
    if (-1 == os_interface_->clockGetTime(&tmp))
    {
        sleep_interval_ns_ = std::chrono::nanoseconds{-1};
        return sleep_interval_ns_;
    }

    if (!wake_up_initialized_)
    {
        if (!score::os::Semaphore::instance().sem_init(&wake_up_, 0, 0U).has_value())
        {
            sleep_interval_ns_ = kInitSemaphoreFailed;
            return sleep_interval_ns_;
        }
        wake_up_initialized_ = true;
    }

    sleep_interval_ns_ = f_sleepIntervalNs;
    return sleep_interval_ns_;
}

std::chrono::nanoseconds CycleTimer::start() noexcept
{
    const int result{os_interface_->clockGetTime(&deadline_)};
    if (0 == result)
    {
        return TimeConversion::convertToNanoSec(deadline_);
    }
    else
    {
        return std::chrono::nanoseconds{0U};
    }
}

int CycleTimer::sleep(const score::cpp::stop_token& f_stopToken, std::chrono::nanoseconds& f_nsOverDeadline_r) noexcept
{
    struct timespec now = {};
    f_nsOverDeadline_r = std::chrono::nanoseconds{0U};
    // If clockGetTime fails, we do not calculate the time (possibly) passed the deadline
    // and will not use the returned timestamp.
    // In case of such clock error, the wait below still waits until the deadline, because the kernel reads the
    // monotonic clock itself.
    if (0 == os_interface_->clockGetTime(&now))
    {
        if ((now.tv_sec > deadline_.tv_sec) || ((now.tv_sec == deadline_.tv_sec) && (now.tv_nsec > deadline_.tv_nsec)))
        {
            const std::chrono::seconds secDiff{now.tv_sec - deadline_.tv_sec};
            const std::chrono::nanoseconds nsDiff{now.tv_nsec - deadline_.tv_nsec};
            // Arithmetic overflow unlikely (deadline would have to be missed by hundreds of years)
            const std::chrono::nanoseconds nsOverDeadlineSigned{nsDiff + secDiff};
            f_nsOverDeadline_r = nsOverDeadlineSigned;
            return kDeadlineAlreadyOver;
        }
    }

    const score::os::Semaphore& semaphore{score::os::Semaphore::instance()};
    // Wakes the wait below when a stop is requested. If the stop was already requested, the callback runs right away
    // and the post is not lost, because the semaphore counts it. If the post fails, the wait still ends at the
    // deadline, and the cyclic loop then sees the stop request.
    const score::cpp::stop_callback wake_up{f_stopToken, [this, &semaphore]() noexcept {
                                                static_cast<void>(semaphore.sem_post(&wake_up_));
                                            }};

    while (!f_stopToken.stop_requested())
    {
        // Measured against CLOCK_MONOTONIC on every platform, so changes of the system time do not affect the cycle.
        const auto result = semaphore.sem_timedwait_monotonic(&wake_up_, &deadline_);
        if (result.has_value())
        {
            // Only a stop request posts the semaphore, which the loop condition checks.
            continue;
        }
        if (result.error() == score::os::Error::Code::kKernelTimeout)
        {
            return 0;
        }
        if (result.error() == score::os::Error::Code::kOperationWasInterruptedBySignal)
        {
            // The deadline is absolute, so waiting again does not extend the cycle.
            continue;
        }
        return result.error().GetOsDependentErrorCode();
    }

    return EINTR;
}

struct timespec& CycleTimer::calcNextShot() noexcept(true)
{
    static_assert(sizeof(long) == 8U, "long is not 64 bit");
    // tv_nsec max retval from clockGetTime()   0,000,000,001,000,000,000 ns (1s)
    // tv_nsec absolute max (long)(64bit)       9,223,372,036,854,775,807 ns
    // sleep_interval_ns_ max (std::chrono::nanoseconds) 60,000,000,000 ns (60s)
    // Overflow can occur after 9223372036854775807 / 60000000000 ~ 153722867 cycles
    // which corresponds to 153722867 * 60s = 9223372020s = 153722867min ~ 2562047h ~ 106751d ~ 292y
    deadline_.tv_nsec += sleep_interval_ns_.count();

    handleNanoSecOverflow();

    return deadline_;
}

void CycleTimer::handleNanoSecOverflow() noexcept(true)
{
    constexpr long k_nanoSecondsPerSecond = std::chrono::nanoseconds{std::chrono::seconds{1}}.count();
    while (deadline_.tv_nsec >= k_nanoSecondsPerSecond)
    {
        deadline_.tv_nsec -= k_nanoSecondsPerSecond;
        ++deadline_.tv_sec;
    }
}

}  // namespace score::mw::lifecycle::internal::saf::timers
