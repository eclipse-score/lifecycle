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
#ifndef TESTS_UTILS_TEST_HELPER_NAMED_SEMAPHORE_HPP
#define TESTS_UTILS_TEST_HELPER_NAMED_SEMAPHORE_HPP

#include <chrono>
#include <cstdint>
#include <string_view>

/// @file
/// A library to provide the ability to:
/// - post to a named semaphore in order to count
/// - wait for a named sempahore to reach a certain value
/// and wait for a named semaphore in order to count.
///
/// Any number of processes can post to the same named semaphore, and another process waits until a given number of
/// posts has been made. This is used to allow a test to check the number of processes that were started.
/// The semaphore is identified by name only; the first process to open it creates it with the value 0.

namespace score::mw::lifecycle::test
{

/// @brief Checks that `name` can be used as a POSIX named semaphore name.
/// @return true if the name is a valid semaphore name.
[[nodiscard]] bool IsValidSemaphoreName(std::string_view name);

/// @brief Posts once to the named semaphore, creating it with the value 0 if it does not exist yet.
/// @details The semaphore is created with mode 0666, so any process can post to and wait on it, regardless of which
///          user the supervisor configures it to run as.
/// @return true if the post succeeded.
[[nodiscard]] bool PostToNamedSemaphore(std::string_view name);

/// @brief Removes the named semaphore, so that the next user starts again from zero.
/// @details Succeeds silently if the semaphore does not exist.
void RemoveNamedSemaphore(std::string_view name);

/// @brief Outcome of WaitForNamedSemaphore().
enum class WaitResult : std::uint8_t
{
    kReached,   ///< `expected_count` posts were observed.
    kTimedOut,  ///< The timeout expired first. The number of posts observed is reported on stderr.
    kError,     ///< The semaphore could not be opened or waited on.
};

/// @brief Waits until the named semaphore has been posted `expected_count` times, creating it if necessary.
/// @details Every observed post is consumed. When the count is reached the semaphore is removed again, so that a
///          later run starts from zero. On timeout or error it is left in place.
/// @param name Name of the semaphore.
/// @param expected_count Number of posts to wait for.
/// @param timeout Maximum time to wait for all of them.
[[nodiscard]] WaitResult
WaitForNamedSemaphore(std::string_view name, std::uint64_t expected_count, std::chrono::seconds timeout);

}  // namespace score::mw::lifecycle::test

#endif  // TESTS_UTILS_TEST_HELPER_NAMED_SEMAPHORE_HPP
