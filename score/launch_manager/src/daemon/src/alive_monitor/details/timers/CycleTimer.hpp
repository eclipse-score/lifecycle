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

#ifndef CYCLETIMER_HPP_INCLUDED
#define CYCLETIMER_HPP_INCLUDED

#include <semaphore.h>
#include <time.h>
#include <cerrno>
#include <chrono>
#include <cstdint>

#include "score/mw/launch_manager/alive_monitor/details/timers/OsClockInterface.hpp"
#include "score/stop_token.hpp"

namespace score::mw::lifecycle::internal::saf::timers
{

/// @brief Features to realize robust cyclic / periodic loops on a POSIX-compliant system (e.g. QNX, Linux)
///
/// @details All direct system calls are wrapped behind an interface for the sake of simpler unit testing w/ possibility
/// for fault injection.
class CycleTimer
{
  public:
    /// @brief sleep() return code in case the deadline was already over before going to sleep
    static constexpr int kDeadlineAlreadyOver{-1};

    /// @brief init() return value if the given system clock interface is a nullptr
    static constexpr std::chrono::nanoseconds kInitNullInterface{-2};

    /// @brief init() return value if the given sleep interval is invalid (zero or negative)
    static constexpr std::chrono::nanoseconds kInitInvalidInterval{-3};

    /// @brief init() return value if the semaphore that ends the sleep early could not be initialized
    static constexpr std::chrono::nanoseconds kInitSemaphoreFailed{-4};

    /// @brief Sets the interface for performing the OS clock system calls.
    /// @param[in] f_osInterface OS clock interface to access clock_gettime() via
    /// OsClockInterface. The pointer allows the interface exchange to enhance testability.
    explicit CycleTimer(const score::mw::lifecycle::internal::saf::timers::OsClockInterface* f_osInterface) noexcept;

    /// @brief Destroys the semaphore that ends the sleep early
    ~CycleTimer() noexcept;

    /// @brief No Copy Constructor
    CycleTimer(const CycleTimer&) = delete;
    /// @brief No Copy Assignment
    CycleTimer& operator=(const CycleTimer&) = delete;
    /// @brief No Move Constructor
    CycleTimer(CycleTimer&&) = delete;
    /// @brief No Move Assignment
    CycleTimer& operator=(CycleTimer&&) = delete;

    /// @brief Initialize the time interval object and check for internal errors, which prevent from incorrect
    /// execution.
    /// @param[in] f_sleepIntervalNs Sleep interval in nanoseconds.
    /// @pre It is expected that the given interval is greater than the clock accuracy.
    /// Validations if the given sleep interval is valid shall be performed before calling this initialization method.
    /// @return the configured interval in nanoseconds on successful initialization,
    /// - -1 if receiving the clock failed,
    /// - -2 if the given system clock interface is a nullptr / invalid ptr,
    /// - -3 if the given parameter f_sleepIntervalNs is invalid,
    /// - -4 if the semaphore that ends the sleep early could not be initialized
    ///
    /// @details Method shall be called after an object creation of type CycleTimer and before entering the cyclic
    /// execution. The method returns immediately right on the first error occurrence. The implementation will set
    /// sleepIntervalNs attribute on success.
    /// @todo Use conversion operators to switch between ms and ns
    std::chrono::nanoseconds init(std::chrono::nanoseconds f_sleepIntervalNs) noexcept;

    /// @brief Start the cyclic timer
    /// @return start timestamp in nano seconds (0ns in case of failure)
    std::chrono::nanoseconds start() noexcept;

    /// @pre init() has been invoked with success
    /// @post calcNextShot() will be invoked
    /// @brief Sleep until a given deadline / absolute time has been reached
    /// @details The sleep is measured against CLOCK_MONOTONIC and ends early as soon as a stop is requested on the
    /// given token, so that a shutdown does not wait for the end of the cycle.
    /// @param[in] f_stopToken          Token on which the stop of the cyclic execution is requested
    /// @param[out] f_nsOverDeadline_r  Number of ns that current time is already past the deadline
    /// @return 0 if the deadline was reached, EINTR if a stop was requested, kDeadlineAlreadyOver if the deadline was
    /// already over, or the error number of a failed wait
    ///
    /// @details On initial entry of the cyclic loop, this method will return immediately,
    /// if no initial time interval has been added.
    int sleep(const score::cpp::stop_token& f_stopToken, std::chrono::nanoseconds& f_nsOverDeadline_r) noexcept;

    /// @pre sleep() has been invoked for one cycle step
    /// @brief Update the time structure handled in 'sleep()'
    /// @return The next deadline until when to sleep.
    ///
    /// @details Increments for the given time interval and normalizes the timespec struct (see 'handleOverflow()').
    struct timespec& calcNextShot() noexcept;

  private:
    /// @pre 'calcNextShot()'
    /// @brief Corrects the timespec object after a time interval increment
    /// @return The adjusted timespec structure. Returned value can be
    /// used to verify the correct adjustment.
    ///
    /// @details Increments seconds and subtract this from the nanoseconds
    /// element, if the nanoseconds element is greater than one second.
    void handleNanoSecOverflow() noexcept;

    /// @brief Interface to perform system calls such as clock_gettime()
    const score::mw::lifecycle::internal::saf::timers::OsClockInterface* os_interface_;

    /// @brief Cycle time interval value in nanoseconds
    std::chrono::nanoseconds sleep_interval_ns_;

    /// @brief Contains the absolute time until when to sleep
    ///
    /// @details is updated and normalized in every cyclic step
    struct timespec deadline_;

    /// @brief Posted when a stop is requested, to end the sleep early
    sem_t wake_up_{};

    /// @brief True once wake_up_ has been initialized
    bool wake_up_initialized_{false};
};

}  // namespace score::mw::lifecycle::internal::saf::timers

#endif
