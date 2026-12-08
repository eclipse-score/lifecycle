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
#include "tests/utils/test_helper/named_semaphore.hpp"

#include <fcntl.h>
#include <semaphore.h>
#include <time.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>

namespace score::mw::lifecycle::test
{
namespace
{
constexpr mode_t kSemaphoreMode = 0666;
constexpr unsigned int kInitialValue = 0U;

/// Opens (creating if necessary) the named semaphore. Returns SEM_FAILED on failure, after reporting it.
sem_t* OpenSemaphore(const std::string& name, const char* operation)
{
    // O_CREAT with an initial value of 0: the first process to get here creates the semaphore, every later one just
    // re-opens the same one by name.
    sem_t* const semaphore = ::sem_open(name.c_str(), O_CREAT, kSemaphoreMode, kInitialValue);
    if (semaphore == SEM_FAILED)
    {
        std::fprintf(
            stderr,
            "named_semaphore: %s: sem_open(\"%s\") failed: %s\n",
            operation,
            name.c_str(),
            std::strerror(errno));
    }
    return semaphore;
}
}  // namespace

bool IsValidSemaphoreName(const std::string_view name)
{
    return !name.empty() && name.front() == '/';
}

bool PostToNamedSemaphore(const std::string_view name)
{
    const std::string semaphore_name{name};
    sem_t* const semaphore = OpenSemaphore(semaphore_name, "post");
    if (semaphore == SEM_FAILED)
    {
        return false;
    }

    const bool posted = ::sem_post(semaphore) == 0;
    if (!posted)
    {
        std::fprintf(
            stderr,
            "named_semaphore: post: sem_post(\"%s\") failed: %s\n",
            semaphore_name.c_str(),
            std::strerror(errno));
    }
    static_cast<void>(::sem_close(semaphore));
    return posted;
}

void RemoveNamedSemaphore(const std::string_view name)
{
    const std::string semaphore_name{name};
    static_cast<void>(::sem_unlink(semaphore_name.c_str()));
}

WaitResult WaitForNamedSemaphore(
    const std::string_view name,
    const std::uint64_t expected_count,
    const std::chrono::seconds timeout)
{
    const std::string semaphore_name{name};
    sem_t* const semaphore = OpenSemaphore(semaphore_name, "wait");
    if (semaphore == SEM_FAILED)
    {
        return WaitResult::kError;
    }

    timespec deadline{};
    if (::clock_gettime(CLOCK_REALTIME, &deadline) != 0)
    {
        std::fprintf(stderr, "named_semaphore: wait: clock_gettime failed: %s\n", std::strerror(errno));
        static_cast<void>(::sem_close(semaphore));
        return WaitResult::kError;
    }
    deadline.tv_sec += static_cast<time_t>(timeout.count());

    std::uint64_t observed = 0U;
    while (observed < expected_count)
    {
        if (::sem_timedwait(semaphore, &deadline) == 0)
        {
            ++observed;
            continue;
        }

        if (errno == EINTR)
        {
            continue;
        }

        static_cast<void>(::sem_close(semaphore));
        if (errno == ETIMEDOUT)
        {
            std::fprintf(
                stderr,
                "named_semaphore: wait: timed out after %llus waiting for \"%s\" to reach %llu (observed %llu)\n",
                static_cast<unsigned long long>(timeout.count()),
                semaphore_name.c_str(),
                static_cast<unsigned long long>(expected_count),
                static_cast<unsigned long long>(observed));
            return WaitResult::kTimedOut;
        }

        std::fprintf(stderr, "named_semaphore: wait: sem_timedwait failed: %s\n", std::strerror(errno));
        return WaitResult::kError;
    }

    static_cast<void>(::sem_close(semaphore));
    static_cast<void>(::sem_unlink(semaphore_name.c_str()));
    return WaitResult::kReached;
}

}  // namespace score::mw::lifecycle::test
