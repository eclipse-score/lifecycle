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

#include "score/mw/launch_manager/process_group_manager/details/ready_condition/delay_ready_condition.hpp"
#include "score/mw/lifecycle/execution_error.h"
#include <gtest/gtest.h>
#include <chrono>
#include <future>

namespace score::mw::lifecycle::internal
{
namespace
{

using namespace std::chrono_literals;

/// @brief A duration which never expires during a test run. A wait which is not ended shows up as a
///        hanging test, never as a flake.
constexpr std::chrono::milliseconds kNeverExpires{std::chrono::hours{1}};

/// @brief A delay which expires quickly.
constexpr std::chrono::milliseconds kShortDelay{10ms};

/// @brief Configures a ready condition whose every termination ends the wait.
constexpr bool kNotSelfTerminating = false;

/// @brief Configures a ready condition whose successful exit does not end the wait.
constexpr bool kSelfTerminating = true;

class DelayReadyConditionTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        RecordProperty("DerivationTechnique", "explorative-testing");
    }

    /// @brief Calls wait() on another thread and returns once that thread is about to enter wait().
    std::future<Result<void>> waitOnOtherThread(const DelayReadyCondition& ready_condition, cpp::stop_token stop_token)
        const
    {
        std::promise<void> entering;
        std::future<void> entering_future = entering.get_future();
        auto result = std::async(
            std::launch::async, [this, &ready_condition, stop_token, entering = std::move(entering)]() mutable {
                entering.set_value();
                return ready_condition.wait(stop_token, process_handle_, kNeverExpires);
            });
        entering_future.wait();
        return result;
    }

    const ProcessHandle process_handle_{42, nullptr};
};

TEST_F(DelayReadyConditionTest, DelayExpiresReturnsSuccess)
{
    RecordProperty(
        "Description",
        "Given a delay shorter than the timeout. "
        "When wait is called. "
        "Then wait returns success, not before the delay has expired.");

    const DelayReadyCondition ready_condition{kShortDelay, kNotSelfTerminating};

    ready_condition.prepare();
    const auto start = std::chrono::steady_clock::now();
    const Result<void> result = ready_condition.wait(cpp::stop_token{}, process_handle_, kNeverExpires);

    EXPECT_TRUE(result.has_value());
    EXPECT_GE(std::chrono::steady_clock::now() - start, kShortDelay);
}

TEST_F(DelayReadyConditionTest, TimeoutShorterThanDelayReturnsTimeout)
{
    RecordProperty(
        "Description",
        "Given a delay longer than the timeout. "
        "When wait is called. "
        "Then wait returns kTimeout once the timeout has expired.");

    const DelayReadyCondition ready_condition{kNeverExpires, kNotSelfTerminating};

    ready_condition.prepare();
    const Result<void> result = ready_condition.wait(cpp::stop_token{}, process_handle_, 10ms);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kTimeout);
}

TEST_F(DelayReadyConditionTest, StoppedTokenReturnsErrorImmediately)
{
    RecordProperty(
        "Description",
        "Given an already stopped stop token. "
        "When wait is called with a delay which never expires. "
        "Then wait returns kGeneralError, which shows it did not wait for the delay.");

    const DelayReadyCondition ready_condition{kNeverExpires, kNotSelfTerminating};
    cpp::stop_source stop_source;
    static_cast<void>(stop_source.request_stop());

    ready_condition.prepare();
    const Result<void> result = ready_condition.wait(stop_source.get_token(), process_handle_, kNeverExpires);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kGeneralError);
}

TEST_F(DelayReadyConditionTest, StopRequestedDuringDelayReturnsError)
{
    RecordProperty(
        "Description",
        "Given wait is blocking on another thread. "
        "When a stop is requested during the delay. "
        "Then wait is unblocked and returns kGeneralError.");

    const DelayReadyCondition ready_condition{kNeverExpires, kNotSelfTerminating};
    cpp::stop_source stop_source;

    ready_condition.prepare();
    auto future = waitOnOtherThread(ready_condition, stop_source.get_token());
    static_cast<void>(stop_source.request_stop());

    const Result<void> result = future.get();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kGeneralError);
}

TEST_F(DelayReadyConditionTest, TerminationBeforeWaitReturnsError)
{
    RecordProperty(
        "Description",
        "Given the process terminated before wait is called. "
        "When wait is called with a delay which never expires. "
        "Then the termination is not lost and wait returns kGeneralError.");

    const DelayReadyCondition ready_condition{kNeverExpires, kNotSelfTerminating};

    ready_condition.prepare();
    ready_condition.handleTermination(process_handle_, 0);
    const Result<void> result = ready_condition.wait(cpp::stop_token{}, process_handle_, kNeverExpires);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kGeneralError);
}

TEST_F(DelayReadyConditionTest, TerminationDuringDelayReturnsError)
{
    RecordProperty(
        "Description",
        "Given wait is blocking on another thread. "
        "When the process terminates during the delay. "
        "Then wait is unblocked and returns kGeneralError.");

    const DelayReadyCondition ready_condition{kNeverExpires, kNotSelfTerminating};

    ready_condition.prepare();
    auto future = waitOnOtherThread(ready_condition, cpp::stop_token{});
    ready_condition.handleTermination(process_handle_, 1);

    const Result<void> result = future.get();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kGeneralError);
}

TEST_F(DelayReadyConditionTest, SelfTerminatingExitZeroDoesNotEndWait)
{
    RecordProperty(
        "Description",
        "Given a self-terminating process which exited with status 0. "
        "When wait is called. "
        "Then the wait continues until the delay has expired and returns success.");

    const DelayReadyCondition ready_condition{kShortDelay, kSelfTerminating};

    ready_condition.prepare();
    ready_condition.handleTermination(process_handle_, 0);
    const Result<void> result = ready_condition.wait(cpp::stop_token{}, process_handle_, kNeverExpires);

    EXPECT_TRUE(result.has_value());
}

TEST_F(DelayReadyConditionTest, SelfTerminatingNonZeroExitReturnsError)
{
    RecordProperty(
        "Description",
        "Given a self-terminating process which exited with a non-zero status. "
        "When wait is called with a delay which never expires. "
        "Then wait returns kGeneralError.");

    const DelayReadyCondition ready_condition{kNeverExpires, kSelfTerminating};

    ready_condition.prepare();
    ready_condition.handleTermination(process_handle_, 1);
    const Result<void> result = ready_condition.wait(cpp::stop_token{}, process_handle_, kNeverExpires);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kGeneralError);
}

TEST_F(DelayReadyConditionTest, PrepareDiscardsTerminationOfPreviousActivation)
{
    RecordProperty(
        "Description",
        "Given a termination reported for a previous activation. "
        "When prepare is called for the next activation and wait is called. "
        "Then the stale termination does not end the wait and wait returns success.");

    const DelayReadyCondition ready_condition{kShortDelay, kNotSelfTerminating};

    ready_condition.prepare();
    ready_condition.handleTermination(process_handle_, 1);
    ready_condition.prepare();
    const Result<void> result = ready_condition.wait(cpp::stop_token{}, process_handle_, kNeverExpires);

    EXPECT_TRUE(result.has_value());
}

}  // namespace
}  // namespace score::mw::lifecycle::internal
