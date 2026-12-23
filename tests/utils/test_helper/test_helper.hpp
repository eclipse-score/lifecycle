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
#ifndef TESTS_UTILS_TEST_HELPER_HPP
#define TESTS_UTILS_TEST_HELPER_HPP

#include <gtest/gtest.h>
#include <chrono>
#include <functional>
#include <initializer_list>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include <score/mw/lifecycle/ilm_control.hpp>

/// @brief Creates an empty file.
/// @return AssertionSuccess if the file is correctly created.
testing::AssertionResult touch_file(std::string_view file_path);

/// @brief Location to store a file signalling that the fallback state has been reached.
constexpr std::string_view fallback_file = "fallback_reached";

/// @brief Location to store a file signalling that the test must be considered failed. Created by the
/// fail_test process; tests assert that it does not exist.
constexpr std::string_view test_failed_file = "test_failed";

/// @brief Prefix of the file storing the number of times a process has crashed so far - used to test ready
/// recovery action
constexpr std::string_view crash_count_file = "crash_count";

/// @return File path to store the crash count for a process configured to crash `crashes_until_success` times
inline std::string crashCountPath(const int crashes_until_success)
{
    return std::string{crash_count_file} + "_" + std::to_string(crashes_until_success);
}

/// @brief What check_clean() does with files that already exist.
enum class CleanMode
{
    /// Leftover files are a failure.
    kFailIfPresent,
    /// Leftover files are removed. Removing a file that cannot be removed is a failure.
    kRemove,
};

/// @brief Call at the start of a test to check for leftover files from a previous run
/// Files can be leftover when running manually on the host system, but otherwise are cleaned up
/// by the test framework.
/// @param[in] files Files to check
/// @param[in] mode Whether leftover files are a failure or are removed
[[nodiscard]]
testing::AssertionResult check_clean(
    std::initializer_list<std::string_view> files,
    CleanMode mode = CleanMode::kFailIfPresent);

namespace detail
{
testing::AssertionResult check_clean_impl(const std::vector<std::string_view>& files, CleanMode mode);

/// @brief Appends `file`, a single file path, or every element of `file`, a range of file paths, to `out`.
template <typename File>
void collect_files(std::vector<std::string_view>& out, const File& file)
{
    if constexpr (std::is_convertible_v<const File&, std::string_view>)
    {
        out.emplace_back(file);
    }
    else
    {
        for (const auto& element : file)
        {
            out.emplace_back(element);
        }
    }
}
}  // namespace detail

/// @brief check_clean() for any mix of file paths and ranges of file paths, e.g. a std::vector<std::string>
/// returned by a helper: `check_clean(componentFiles("a"), componentFiles("b"), fallback_file)`.
/// Leftover files are a failure. To remove them instead, pass CleanMode::kRemove as first argument.
/// The arguments only have to live until the end of the call, so temporaries are fine.
template <
    typename... Files,
    typename = std::enable_if_t<(sizeof...(Files) > 0U) && (!std::is_same_v<std::decay_t<Files>, CleanMode> && ...)>>
[[nodiscard]]
testing::AssertionResult check_clean(const Files&... files)
{
    return check_clean(CleanMode::kFailIfPresent, files...);
}

/// @copydoc check_clean(const Files&...)
/// @param[in] mode Whether leftover files are a failure or are removed
template <typename... Files, typename = std::enable_if_t<(sizeof...(Files) > 0U)>>
[[nodiscard]]
testing::AssertionResult check_clean(const CleanMode mode, const Files&... files)
{
    std::vector<std::string_view> all_files;
    (detail::collect_files(all_files, files), ...);
    return detail::check_clean_impl(all_files, mode);
}

/// @brief Waits until all of `files` exist. The timeout applies to all files together, not to each one.
/// @return AssertionSuccess if every file appeared within the timeout, otherwise a failure naming the missing files.
[[nodiscard]]
testing::AssertionResult wait_for_files(
    std::initializer_list<std::string_view> files,
    std::chrono::milliseconds timeout = std::chrono::seconds(3));

/// @brief Waits until `file` exists.
/// @return AssertionSuccess if the file appeared within the timeout.
[[nodiscard]]
testing::AssertionResult wait_for_file(
    std::string_view file,
    std::chrono::milliseconds timeout = std::chrono::seconds(3));

using score::mw::lifecycle::RunTargetActivationSource;
using score::mw::lifecycle::RunTargetName;

/// @brief Hands one activation event over from the activation callback to the test thread (single-slot queue).
/// Blocks while the previous event has not been consumed yet.
void activation_received_callback(RunTargetActivationSource source, RunTargetName target);

/// @brief Blocks until an event is available, then passes it to `callback` and frees the slot.
/// If no event arrives within `timeout`, a non-fatal test failure is recorded and `callback` is not invoked.
void wait_for_activation(
    std::function<void(RunTargetActivationSource source, RunTargetName target)> callback,
    std::chrono::milliseconds timeout = std::chrono::seconds(10));

/// @brief Call to wait for the given timeout. In that time we expect to see no events
///   If an event is received, we fail the test.
/// @param timeout The timeout in milliseconds to monitor for events
void expect_no_events(const std::chrono::milliseconds timeout);
#endif  // TESTS_UTILS_TEST_HELPER_HPP
