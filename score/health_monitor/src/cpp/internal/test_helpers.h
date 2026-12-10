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

#ifndef SCORE_HEALTH_MONITOR_INTERNAL_TEST_HELPERS_H
#define SCORE_HEALTH_MONITOR_INTERNAL_TEST_HELPERS_H

#include "score/health_monitor/error.h"
#include "score/health_monitor/src/cpp/internal/health_monitor_config.h"
#include "score/health_monitor/tag.h"
#include "score/health_monitor/time_range.h"
#include "score/mw/log/logging.h"
#include "score/mw/log/recorder.h"
#include "score/result/result.h"

#include <gtest/gtest.h>

#include <chrono>
#include <initializer_list>
#include <thread>
#include <vector>

namespace score::health_monitor::details
{

constexpr std::chrono::seconds kWaitTimeout{10};

/// @brief Polls `condition` every millisecond until it holds or the timeout passes, and returns whether it held.
template <typename Condition>
bool WaitFor(Condition condition, const std::chrono::steady_clock::duration timeout = kWaitTimeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!condition())
    {
        if (std::chrono::steady_clock::now() >= deadline)
        {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    return true;
}

/// @brief Fails the calling test unless `result` holds the error `code`.
template <typename T>
void ExpectError(const score::Result<T>& result, const ErrorCode code)
{
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), MakeError(code));
}

/// @brief Returns the range `[min, max]`.
/// @note Aborts if the range is not valid, so use it only for ranges that the test expects to be valid.
inline TimeRange MakeRange(const std::chrono::milliseconds min, const std::chrono::milliseconds max)
{
    return TimeRange::Create(min, max).value();
}

/// @brief Returns a node for `state` with a transition to every state of `allowed_states`.
/// @note A brace list of tags does not compile, because it copies its elements and a tag is not copyable.
inline StateNodeConfig MakeStateNode(const StateTagView state, const std::initializer_list<StateTagView> allowed_states)
{
    StateNodeConfig node{StateTag{state}, {}};
    node.allowed_states.reserve(allowed_states.size());
    for (const StateTagView allowed_state : allowed_states)
    {
        node.allowed_states.emplace_back(allowed_state);
    }
    return node;
}

/// @brief Returns the configuration of logic monitor `tag`, which starts in `a` and can move from `a` to `b` and back.
inline LogicMonitorConfig TwoStateLogicConfig(const MonitorTagView tag, const StateTagView a, const StateTagView b)
{
    LogicMonitorConfig logic{MonitorTag{tag}, StateTag{a}, {}};
    logic.states.push_back(MakeStateNode(a, {b}));
    logic.states.push_back(MakeStateNode(b, {a}));
    return logic;
}

/// @brief Routes every log message to `recorder` until destroyed, then restores the default recorder.
class ScopedLogRecorder final
{
  public:
    explicit ScopedLogRecorder(score::mw::log::Recorder& recorder) noexcept
    {
        score::mw::log::SetLogRecorder(&recorder);
    }
    ScopedLogRecorder(const ScopedLogRecorder&) = delete;
    ScopedLogRecorder(ScopedLogRecorder&&) = delete;
    ScopedLogRecorder& operator=(const ScopedLogRecorder&) = delete;
    ScopedLogRecorder& operator=(ScopedLogRecorder&&) = delete;
    ~ScopedLogRecorder() noexcept
    {
        score::mw::log::SetLogRecorder(nullptr);
    }
};

}  // namespace score::health_monitor::details

#endif  // SCORE_HEALTH_MONITOR_INTERNAL_TEST_HELPERS_H
