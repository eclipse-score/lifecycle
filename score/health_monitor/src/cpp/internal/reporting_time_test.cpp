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

#include "score/health_monitor/src/cpp/internal/health_monitor_impl.h"

#include "score/health_monitor/deadline.h"
#include "score/health_monitor/deadline_monitor.h"
#include "score/health_monitor/heartbeat_monitor.h"
#include "score/health_monitor/logic_monitor.h"
#include "score/health_monitor/src/cpp/internal/test_helpers.h"
#include "score/mw/log/recorder_mock.h"
#include "score/os/time.h"

#include <score/utility.hpp>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Each test measures the longest of 500 000 reports three times, each time on a monitor with the same configuration:
// baseline: the monitor is the only one in its health monitor, and that health monitor is not started.
// aged: the baseline monitor after one million reports.
// crowded: the monitor and 300 monitors of each kind are in a started health monitor with 5 ms cycles.
// The longest aged and the longest crowded report must stay below three times the longest baseline report.
// The tests show this independence, not a worst-case execution time.

namespace score::health_monitor::details
{
namespace
{

using namespace std::chrono_literals;

/// @brief Supervisor client that counts alive notifications.
class CountingSupervisorClient final : public SupervisorClient
{
  public:
    explicit CountingSupervisorClient(std::atomic<std::size_t>& notifications) noexcept : notifications_{notifications}
    {
    }

    score::Result<void> Connect() noexcept override
    {
        return {};
    }

    void NotifyAlive() noexcept override
    {
        notifications_.fetch_add(1U);
    }

  private:
    std::atomic<std::size_t>& notifications_;
};

/// @brief Returns the time of the longest of `kMeasuredCalls` `report()` calls.
/// @note The function runs warm-up calls first and does not time them, because the first call would set the maximum.
/// The measured calls span several 5 ms cycles, so some of them overlap an evaluation of the worker.
template <typename Report>
std::chrono::nanoseconds LongestCall(Report report)
{
    constexpr std::size_t kWarmUpCalls{10'000U};
    constexpr std::size_t kMeasuredCalls{500'000U};
    for (std::size_t call{0U}; call < kWarmUpCalls; ++call)
    {
        report();
    }
    std::chrono::nanoseconds longest{0};
    for (std::size_t call{0U}; call < kMeasuredCalls; ++call)
    {
        const auto start = std::chrono::steady_clock::now();
        report();
        const auto elapsed = std::chrono::steady_clock::now() - start;
        longest = std::max(longest, std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed));
    }
    return longest;
}

std::string OtherTag(const std::string& kind, const std::size_t index)
{
    return "other " + kind + " monitor " + std::to_string(index);
}

/// @brief Times of the longest report, and whether the worker notified alive after the crowded measurement.
struct Times
{
    std::chrono::nanoseconds baseline{0};
    std::chrono::nanoseconds aged{0};
    std::chrono::nanoseconds crowded{0};
    bool notified_after_crowded{false};
};

void ExpectIndependent(const Times& times)
{
    /// @brief Largest allowed ratio of the aged or the crowded time to the baseline time.
    constexpr double kMaxRatio{3.0};
    const std::string message{
        "longest call: baseline " + std::to_string(times.baseline.count()) + " ns, aged " +
        std::to_string(times.aged.count()) + " ns, crowded " + std::to_string(times.crowded.count()) + " ns"};
    const double limit{kMaxRatio * static_cast<double>(times.baseline.count())};
    EXPECT_LT(static_cast<double>(times.aged.count()), limit) << "aged too slow, " << message;
    EXPECT_LT(static_cast<double>(times.crowded.count()), limit) << "crowded too slow, " << message;
}

struct MeasuredDeadline
{
    Taken<DeadlineMonitor> monitor;
    Taken<Deadline> deadline;
};

class ReportingTimeTest : public ::testing::Test
{
  protected:
    static constexpr std::size_t kOtherMonitorsPerKind{300U};

    /// @brief Returns a configuration without monitors and with 5 ms cycles.
    static HealthMonitorConfig Config()
    {
        HealthMonitorConfig config;
        config.internal_processing_cycle = 5ms;
        config.supervisor_api_cycle = 5ms;
        return config;
    }

    /// @brief Adds `kOtherMonitorsPerKind` monitors of each kind that pass every evaluation of a test and log nothing.
    static void AddOtherMonitors(HealthMonitorConfig& config)
    {
        const DeadlineTag kOtherDeadline{"other deadline"};
        const StateTag kOtherStateA{"other first state"};
        const StateTag kOtherStateB{"other second state"};
        for (std::size_t index{0U}; index < kOtherMonitorsPerKind; ++index)
        {
            // The deadline never starts.
            config.deadline_monitors.push_back(DeadlineMonitorConfig{MonitorTag{OtherTag("deadline", index)}, {}});
            config.deadline_monitors.back().deadlines.push_back(
                DeadlineConfig{DeadlineTag{kOtherDeadline.View()}, TimeRange{0ms, 5000ms}});
            // The minimum is above half the 5 ms cycle, as the health monitor requires.
            // The range ends after the test, so the monitor passes without heartbeats.
            config.heartbeat_monitors.push_back(
                HeartbeatMonitorConfig{MonitorTag{OtherTag("heartbeat", index)}, TimeRange{10ms, 60000ms}});
            // The monitor stays in its initial state.
            const std::string logic_tag{OtherTag("logic", index)};
            config.logic_monitors.push_back(TwoStateLogicConfig(MonitorTagView{logic_tag}, kOtherStateA, kOtherStateB));
        }
    }

    std::unique_ptr<HealthMonitorImpl> Create(HealthMonitorConfig config)
    {
        auto created = HealthMonitorImpl::Create(
            std::move(config), std::make_unique<CountingSupervisorClient>(notifications_), score::os::Time::instance());
        if (!created.has_value())
        {
            return nullptr;
        }
        return std::move(created).value();
    }

    /// @brief Takes the monitors of `AddOtherMonitors()`, so that the health monitor can start.
    void TakeOtherMonitors(HealthMonitorImpl& health_monitor)
    {
        for (std::size_t index{0U}; index < kOtherMonitorsPerKind; ++index)
        {
            auto deadline_monitor = health_monitor.GetDeadlineMonitor(MonitorTagView{OtherTag("deadline", index)});
            auto heartbeat_monitor = health_monitor.GetHeartbeatMonitor(MonitorTagView{OtherTag("heartbeat", index)});
            auto logic_monitor = health_monitor.GetLogicMonitor(MonitorTagView{OtherTag("logic", index)});
            ASSERT_TRUE(deadline_monitor.has_value());
            ASSERT_TRUE(heartbeat_monitor.has_value());
            ASSERT_TRUE(logic_monitor.has_value());
            other_deadline_monitors_.push_back(std::move(deadline_monitor).value());
            other_heartbeat_monitors_.push_back(std::move(heartbeat_monitor).value());
            other_logic_monitors_.push_back(std::move(logic_monitor).value());
        }
    }

    /// @brief Measures `report` on the monitor of `add_measured` in the three variants of this file.
    /// @param take_measured Takes the monitor from the health monitor, or returns an empty optional.
    /// @param check Runs after each measurement.
    template <typename AddMeasured, typename TakeMeasured, typename Report, typename Check>
    void Measure(AddMeasured add_measured, TakeMeasured take_measured, Report report, Check check)
    {
        constexpr std::size_t kAgeingCalls{1'000'000U};
        auto alone_config = Config();
        add_measured(alone_config);
        const auto alone = Create(std::move(alone_config));
        ASSERT_NE(alone, nullptr);
        auto monitor = take_measured(*alone);
        ASSERT_TRUE(monitor.has_value());
        times_.baseline = LongestCall([&report, &monitor] {
            report(*monitor);
        });
        check(*monitor);

        for (std::size_t call{0U}; call < kAgeingCalls; ++call)
        {
            report(*monitor);
        }
        times_.aged = LongestCall([&report, &monitor] {
            report(*monitor);
        });
        check(*monitor);

        auto crowded_config = Config();
        add_measured(crowded_config);
        AddOtherMonitors(crowded_config);
        const auto crowded = Create(std::move(crowded_config));
        ASSERT_NE(crowded, nullptr);
        ASSERT_NO_FATAL_FAILURE(TakeOtherMonitors(*crowded));
        auto crowded_monitor = take_measured(*crowded);
        ASSERT_TRUE(crowded_monitor.has_value());
        ASSERT_TRUE(crowded->Start().has_value());
        const std::size_t notifications_before{notifications_.load()};
        ASSERT_TRUE(WaitFor([this, notifications_before] {
            return notifications_.load() > notifications_before;
        })) << "the worker does not notify alive before the crowded measurement";
        times_.crowded = LongestCall([&report, &crowded_monitor] {
            report(*crowded_monitor);
        });
        check(*crowded_monitor);
        const std::size_t notifications_after{notifications_.load()};
        times_.notified_after_crowded = WaitFor(
            [this, notifications_after] {
                return notifications_.load() > notifications_after;
            },
            1s);
    }

    // The worker logs through `mw::log`, so the console backend adds no load to a measurement.
    ::testing::NiceMock<score::mw::log::RecorderMock> recorder_;
    const ScopedLogRecorder scoped_recorder_{recorder_};
    // The supervisor client refers to the count, so the count outlives the health monitors.
    std::atomic<std::size_t> notifications_{0U};
    std::vector<Taken<DeadlineMonitor>> other_deadline_monitors_;
    std::vector<Taken<HeartbeatMonitor>> other_heartbeat_monitors_;
    std::vector<Taken<LogicMonitor>> other_logic_monitors_;
    Times times_;
};

TEST_F(ReportingTimeTest, HeartbeatTimeDependsOnlyOnItsMonitor)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__bounded_api");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description", "Check that a heartbeat takes no longer after a million heartbeats or next to other monitors.");
    const MonitorTag kHeartbeatMonitor{"measured heartbeat monitor"};

    ASSERT_NO_FATAL_FAILURE(Measure(
        [&kHeartbeatMonitor](HealthMonitorConfig& config) {
            config.heartbeat_monitors.push_back(
                HeartbeatMonitorConfig{MonitorTag{kHeartbeatMonitor.View()}, TimeRange{10ms, 60000ms}});
        },
        [&kHeartbeatMonitor](HealthMonitorImpl& health_monitor) -> std::optional<Taken<HeartbeatMonitor>> {
            auto monitor = health_monitor.GetHeartbeatMonitor(kHeartbeatMonitor);
            if (!monitor.has_value())
            {
                return std::nullopt;
            }
            return std::move(monitor).value();
        },
        [](Taken<HeartbeatMonitor>& monitor) {
            monitor->Heartbeat();
        },
        [](Taken<HeartbeatMonitor>&) {
        }));

    // Many heartbeats in one cycle fail the next evaluation.
    // The worker stops after that evaluation.
    // A heartbeat takes the same steps before and after that evaluation.
    ExpectIndependent(times_);
}

TEST_F(ReportingTimeTest, DeadlineStartAndStopTimeDependsOnlyOnItsMonitor)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__bounded_api");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description",
        "Check that a deadline start and stop take no longer after a million of them or next to other monitors.");
    const MonitorTag kDeadlineMonitor{"measured deadline monitor"};
    const DeadlineTag kDeadline{"measured deadline"};

    ASSERT_NO_FATAL_FAILURE(Measure(
        [&kDeadlineMonitor, &kDeadline](HealthMonitorConfig& config) {
            config.deadline_monitors.push_back(DeadlineMonitorConfig{MonitorTag{kDeadlineMonitor.View()}, {}});
            config.deadline_monitors.back().deadlines.push_back(
                DeadlineConfig{DeadlineTag{kDeadline.View()}, TimeRange{0ms, 5000ms}});
        },
        [&kDeadlineMonitor, &kDeadline](HealthMonitorImpl& health_monitor) -> std::optional<MeasuredDeadline> {
            auto monitor = health_monitor.GetDeadlineMonitor(kDeadlineMonitor);
            if (!monitor.has_value())
            {
                return std::nullopt;
            }
            auto deadline = monitor.value()->GetDeadline(kDeadline);
            if (!deadline.has_value())
            {
                return std::nullopt;
            }
            return MeasuredDeadline{std::move(monitor).value(), std::move(deadline).value()};
        },
        [](MeasuredDeadline& measured) {
            auto handle = measured.deadline->Start();
            if (handle.has_value())
            {
                handle.value().Stop();
            }
        },
        // A start fails after a failed stop.
        [](MeasuredDeadline& measured) {
            const auto handle = measured.deadline->Start();
            EXPECT_TRUE(handle.has_value());
        }));

    EXPECT_TRUE(times_.notified_after_crowded) << "an evaluation failed during the crowded measurement";
    ExpectIndependent(times_);
}

TEST_F(ReportingTimeTest, TransitionTimeDependsOnlyOnItsMonitor)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__bounded_api");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description",
        "Check that a state transition takes no longer after a million transitions or next to other monitors.");
    const MonitorTag kLogicMonitor{"measured logic monitor"};
    const StateTag kStateA{"measured first state"};
    const StateTag kStateB{"measured second state"};

    // One report is a transition from A to B and one back, so every report starts in A.
    ASSERT_NO_FATAL_FAILURE(Measure(
        [&kLogicMonitor, &kStateA, &kStateB](HealthMonitorConfig& config) {
            config.logic_monitors.push_back(TwoStateLogicConfig(kLogicMonitor, kStateA, kStateB));
        },
        [&kLogicMonitor](HealthMonitorImpl& health_monitor) -> std::optional<Taken<LogicMonitor>> {
            auto monitor = health_monitor.GetLogicMonitor(kLogicMonitor);
            if (!monitor.has_value())
            {
                return std::nullopt;
            }
            return std::move(monitor).value();
        },
        [&kStateA, &kStateB](Taken<LogicMonitor>& monitor) {
            score::cpp::ignore = monitor->Transition(kStateB);
            score::cpp::ignore = monitor->Transition(kStateA);
        },
        // A failed transition leaves the monitor in an error state.
        // `State()` fails then.
        [&kStateA](Taken<LogicMonitor>& monitor) {
            const auto state = monitor->State();
            EXPECT_TRUE(state.has_value() && (state.value() == kStateA));
        }));

    EXPECT_TRUE(times_.notified_after_crowded) << "an evaluation failed during the crowded measurement";
    ExpectIndependent(times_);
}

}  // namespace
}  // namespace score::health_monitor::details
