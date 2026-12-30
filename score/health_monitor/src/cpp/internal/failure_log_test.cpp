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

#include "score/health_monitor/src/cpp/deadline_monitor/deadline_monitor_impl.h"
#include "score/health_monitor/src/cpp/heartbeat_monitor/heartbeat_monitor_impl.h"
#include "score/health_monitor/src/cpp/internal/fake_monotonic_time.h"
#include "score/health_monitor/src/cpp/internal/monitor_evaluator.h"
#include "score/health_monitor/src/cpp/internal/test_helpers.h"
#include "score/health_monitor/src/cpp/logic_monitor/logic_monitor_impl.h"
#include "score/mw/log/recorder_mock.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace score::health_monitor;
using namespace score::health_monitor::details;
using namespace std::chrono_literals;
using ::testing::_;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::NiceMock;
using ::testing::StrictMock;

namespace
{

using TimePoint = std::chrono::steady_clock::time_point;

const TimePoint kCreation{100s};
const TimeRange kRange{80ms, 120ms};
const DeadlineTag kDeadline{"deadline"};

/// @brief Collects each log record of one evaluation as a line of text.
/// Every time in the tests is an offset from `kCreation`.
class FailureLogTest : public ::testing::Test
{
  protected:
    FailureLogTest()
    {
        ReportMonotonicTime(time_, now_);
        ON_CALL(recorder_, StartRecord(_, _))
            .WillByDefault([this](const std::string_view, const score::mw::log::LogLevel) {
                lines_.emplace_back();
                return score::cpp::optional<score::mw::log::SlotHandle>{score::mw::log::SlotHandle{}};
            });
        ON_CALL(recorder_, LogStringView(_, _))
            .WillByDefault([this](const score::mw::log::SlotHandle&, const std::string_view text) {
                lines_.back().append(text).append(" ");
            });
    }

    /// @brief Returns a monitor whose deadline `kDeadline` has the range `kRange`.
    std::shared_ptr<DeadlineMonitorImpl> MakeDeadlineMonitor(const MonitorTagView tag)
    {
        std::vector<DeadlineConfig> deadlines;
        deadlines.push_back(DeadlineConfig{DeadlineTag{kDeadline.View()}, kRange});
        auto result = DeadlineMonitorImpl::Create(tag, deadlines, time_);
        return result.has_value() ? std::move(result).value() : nullptr;
    }

    /// @brief Returns a monitor with the range `kRange`.
    std::shared_ptr<HeartbeatMonitorImpl> MakeHeartbeatMonitor(const MonitorTagView tag)
    {
        auto result = HeartbeatMonitorImpl::Create(tag, kRange, 100ms, time_);
        return result.has_value() ? std::move(result).value() : nullptr;
    }

    void HeartbeatAt(HeartbeatMonitorImpl& monitor, const std::chrono::steady_clock::duration time)
    {
        now_ = kCreation + time;
        monitor.Heartbeat();
    }

    /// @brief Expects that `monitor` fails at `time` and logs one line with `tag` and `failure`.
    void ExpectLoggedFailure(
        MonitorEvaluator& monitor,
        const std::chrono::steady_clock::duration time,
        const std::string& tag,
        const std::string& failure)
    {
        now_ = kCreation + time;
        // Reporting calls can log too. The recorder is active only during the evaluation, so it misses their records.
        const ScopedLogRecorder scoped_recorder{recorder_};
        EXPECT_FALSE(monitor.Evaluate(kCreation));
        EXPECT_THAT(lines_, ElementsAre(AllOf(HasSubstr(tag), HasSubstr(failure))));
    }

    TimePoint now_{kCreation};
    StrictMock<score::os::TimeMock> time_;
    NiceMock<score::mw::log::RecorderMock> recorder_;
    std::vector<std::string> lines_;
};

}  // namespace

TEST_F(FailureLogTest, LogsAnEarlyStop)
{
    RecordProperty(
        "PartiallyVerifies", "comp_req__health_monitor__failure_log, comp_req__health_monitor__dl_too_early");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description",
        "Check that a deadline that stopped too early is logged with the monitor tag and the failure type.");

    const auto monitor = MakeDeadlineMonitor(MonitorTagView{"early deadline monitor"});
    ASSERT_NE(monitor, nullptr);
    auto deadline = monitor->GetDeadline(kDeadline);
    ASSERT_TRUE(deadline.has_value());
    now_ = kCreation + 10ms;
    auto handle = deadline.value()->Start();
    ASSERT_TRUE(handle.has_value());
    now_ = kCreation + 20ms;
    handle.value().Stop();

    ExpectLoggedFailure(*monitor, 20ms, "early deadline monitor", "finished too early");
}

TEST_F(FailureLogTest, LogsAMissedDeadline)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__failure_log, comp_req__health_monitor__dl_no_stop");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty("Description", "Check that a missed deadline is logged with the monitor tag and the failure type.");

    const auto monitor = MakeDeadlineMonitor(MonitorTagView{"missed deadline monitor"});
    ASSERT_NE(monitor, nullptr);
    auto deadline = monitor->GetDeadline(kDeadline);
    ASSERT_TRUE(deadline.has_value());
    now_ = kCreation + 10ms;
    auto handle = deadline.value()->Start();
    ASSERT_TRUE(handle.has_value());

    ExpectLoggedFailure(*monitor, 131ms, "missed deadline monitor", "missed!");
}

TEST_F(FailureLogTest, LogsALateStop)
{
    RecordProperty(
        "PartiallyVerifies", "comp_req__health_monitor__failure_log, comp_req__health_monitor__dl_late_stop");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description",
        "Check that a deadline that stopped too late is logged with the monitor tag and the failure type.");

    const auto monitor = MakeDeadlineMonitor(MonitorTagView{"late deadline monitor"});
    ASSERT_NE(monitor, nullptr);
    auto deadline = monitor->GetDeadline(kDeadline);
    ASSERT_TRUE(deadline.has_value());
    now_ = kCreation + 10ms;
    auto handle = deadline.value()->Start();
    ASSERT_TRUE(handle.has_value());
    // The maximum ends at 130 ms, so the stop is late and leaves the deadline running for the evaluation.
    now_ = kCreation + 131ms;
    handle.value().Stop();

    ExpectLoggedFailure(*monitor, 131ms, "late deadline monitor", "missed!");
}

TEST_F(FailureLogTest, LogsAnEarlyHeartbeat)
{
    RecordProperty(
        "PartiallyVerifies", "comp_req__health_monitor__failure_log, comp_req__health_monitor__hb_too_early");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description", "Check that a too early heartbeat is logged with the monitor tag and the failure type.");

    const auto monitor = MakeHeartbeatMonitor(MonitorTagView{"early heartbeat monitor"});
    ASSERT_NE(monitor, nullptr);
    HeartbeatAt(*monitor, 79ms);

    ExpectLoggedFailure(*monitor, 100ms, "early heartbeat monitor", "Heartbeat occurred too early");
}

TEST_F(FailureLogTest, LogsALateHeartbeat)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__failure_log, comp_req__health_monitor__hb_too_late");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description", "Check that a too late heartbeat is logged with the monitor tag and the failure type.");

    const auto monitor = MakeHeartbeatMonitor(MonitorTagView{"late heartbeat monitor"});
    ASSERT_NE(monitor, nullptr);
    HeartbeatAt(*monitor, 121ms);

    ExpectLoggedFailure(*monitor, 121ms, "late heartbeat monitor", "Heartbeat occurred too late");
}

TEST_F(FailureLogTest, LogsAMissingHeartbeat)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__failure_log, comp_req__health_monitor__hb_too_late");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description", "Check that a missing heartbeat is logged with the monitor tag and the failure type.");

    const auto monitor = MakeHeartbeatMonitor(MonitorTagView{"missing heartbeat monitor"});
    ASSERT_NE(monitor, nullptr);

    ExpectLoggedFailure(*monitor, 121ms, "missing heartbeat monitor", "No heartbeat detected");
}

TEST_F(FailureLogTest, LogsMultipleHeartbeats)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__failure_log, comp_req__health_monitor__hb_multiple");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description", "Check that multiple heartbeats are logged with the monitor tag and the failure type.");

    const auto monitor = MakeHeartbeatMonitor(MonitorTagView{"multiple heartbeat monitor"});
    ASSERT_NE(monitor, nullptr);
    HeartbeatAt(*monitor, 90ms);
    HeartbeatAt(*monitor, 100ms);

    ExpectLoggedFailure(*monitor, 100ms, "multiple heartbeat monitor", "Multiple heartbeats detected");
}

TEST_F(FailureLogTest, LogsAnInvalidTransition)
{
    RecordProperty(
        "PartiallyVerifies", "comp_req__health_monitor__failure_log, comp_req__health_monitor__lg_invalid_trans");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description", "Check that an invalid transition is logged with the monitor tag and the failure type.");

    const LogicMonitorConfig config{
        TwoStateLogicConfig(MonitorTagView{"invalid transition monitor"}, StateTagView{"a"}, StateTagView{"b"})};
    auto result = LogicMonitorImpl::Create(config.tag, config.initial_state, config.states);
    ASSERT_TRUE(result.has_value());
    const auto monitor = std::move(result).value();
    ASSERT_FALSE(monitor->Transition(StateTagView{"a"}).has_value());

    ExpectLoggedFailure(*monitor, 100ms, "invalid transition monitor", "InvalidTransition");
}
