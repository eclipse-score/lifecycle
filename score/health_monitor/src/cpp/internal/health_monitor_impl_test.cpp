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

#include "score/health_monitor/error.h"
#include "score/health_monitor/src/cpp/internal/mock_supervisor_client.h"
#include "score/health_monitor/src/cpp/internal/test_helpers.h"
#include "score/mw/log/recorder_mock.h"
#include "score/os/time.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

using namespace score::health_monitor;
using namespace score::health_monitor::details;
using namespace std::chrono_literals;
using ::testing::AnyNumber;
using ::testing::InSequence;
using ::testing::Invoke;
using ::testing::StrictMock;

namespace
{

const MonitorTag kHeartbeat{"heartbeat"};
const MonitorTag kSecondHeartbeat{"second_heartbeat"};
const MonitorTag kLogic{"logic"};
const MonitorTag kDeadlineMonitor{"deadline"};
const DeadlineTag kDeadlineA{"deadline_a"};
const MonitorTag kUnknown{"unknown"};
const StateTag kStateA{"a"};
const StateTag kStateB{"b"};
const StateTag kStateOther{"other"};
score::Result<void> Success()
{
    return {};
}

/// @brief Health monitor with heartbeat monitors "heartbeat" and "second_heartbeat" over a strict client mock.
/// Cycles are short because the worker runs on real time.
class HealthMonitorImplTest : public ::testing::Test
{
  protected:
    static constexpr std::chrono::milliseconds kInternalCycle{10};
    /// @brief Heartbeat range wide enough that an unattended monitor stays healthy for the whole test.
    static constexpr std::chrono::milliseconds kHealthyMin{1000};
    static constexpr std::chrono::milliseconds kHealthyMax{5000};
    /// @brief Heartbeat range that a monitor without heartbeats leaves within about 50 ms.
    static constexpr std::chrono::milliseconds kShortMin{20};
    static constexpr std::chrono::milliseconds kShortMax{40};

    void Create(
        const std::chrono::milliseconds range_min,
        const std::chrono::milliseconds range_max,
        const bool second_monitor = false)
    {
        HealthMonitorImpl::Config config;
        config.heartbeat_monitors.push_back(
            HealthMonitorImpl::Config::HeartbeatMonitorConfig{kHeartbeat, TimeRange{range_min, range_max}});
        if (second_monitor)
        {
            config.heartbeat_monitors.push_back(
                HealthMonitorImpl::Config::HeartbeatMonitorConfig{kSecondHeartbeat, TimeRange{range_min, range_max}});
        }
        config.internal_processing_cycle = kInternalCycle;
        config.supervisor_api_cycle = 10ms;

        CreateFrom(config);
    }

    void CreateWithLogic()
    {
        HealthMonitorImpl::Config config;
        config.heartbeat_monitors.push_back(
            HealthMonitorImpl::Config::HeartbeatMonitorConfig{kHeartbeat, TimeRange{kHealthyMin, kHealthyMax}});
        config.logic_monitors.push_back(
            HealthMonitorImpl::Config::LogicMonitorConfig{
                kLogic, kStateA, {StateNode{kStateA, {kStateB}}, StateNode{kStateB, {kStateA}}}});
        config.internal_processing_cycle = kInternalCycle;
        config.supervisor_api_cycle = 10ms;

        CreateFrom(config);
    }

    /// @brief Creates `monitor_` with a heartbeat monitor and a deadline monitor with "deadline_a" in `[min, max]`.
    /// Adds a logic monitor if `with_logic` is set.
    void CreateWithDeadline(
        const std::chrono::milliseconds min,
        const std::chrono::milliseconds max,
        const bool with_logic = false)
    {
        CreateFrom(ConfigWithDeadline(min, max, with_logic));
    }

    /// @brief Returns the configuration that `CreateWithDeadline()` creates `monitor_` from.
    static HealthMonitorImpl::Config
    ConfigWithDeadline(const std::chrono::milliseconds min, const std::chrono::milliseconds max, const bool with_logic)
    {
        HealthMonitorImpl::Config config;
        config.heartbeat_monitors.push_back(
            HealthMonitorImpl::Config::HeartbeatMonitorConfig{kHeartbeat, TimeRange{kHealthyMin, kHealthyMax}});
        std::vector<DeadlineConfig> deadlines;
        deadlines.push_back(DeadlineConfig{kDeadlineA, TimeRange{min, max}});
        config.deadline_monitors.push_back(
            HealthMonitorImpl::Config::DeadlineMonitorConfig{kDeadlineMonitor, std::move(deadlines)});
        if (with_logic)
        {
            config.logic_monitors.push_back(
                HealthMonitorImpl::Config::LogicMonitorConfig{
                    kLogic, kStateA, {StateNode{kStateA, {kStateB}}, StateNode{kStateB, {kStateA}}}});
        }
        config.internal_processing_cycle = kInternalCycle;
        config.supervisor_api_cycle = 10ms;
        return config;
    }

    /// @brief Creates `monitor_` from `config` with a new strict client mock.
    void CreateFrom(const HealthMonitorImpl::Config& config)
    {
        auto client = std::make_unique<StrictMock<SupervisorClientMock>>();
        client_ = client.get();
        auto result = HealthMonitorImpl::Create(config, std::move(client), score::os::Time::instance());
        ASSERT_TRUE(result.has_value());
        monitor_ = std::move(result).value();
    }

    void ExpectConnectAndNotify()
    {
        EXPECT_CALL(*client_, Connect()).WillOnce(Invoke(&Success));
        EXPECT_CALL(*client_, NotifyAlive()).Times(AnyNumber());
    }

    /// @brief Counts `NotifyAlive` calls, declared before `monitor_` so the worker never outlives it.
    std::atomic<int> notifications_{0};
    StrictMock<SupervisorClientMock>* client_{nullptr};
    std::unique_ptr<HealthMonitorImpl> monitor_;
};

}  // namespace

TEST_F(HealthMonitorImplTest, HeartbeatMonitorCanBeTakenOnce)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_once");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that GetHeartbeatMonitor returns a configured monitor.");

    Create(kHealthyMin, kHealthyMax);

    auto result = monitor_->GetHeartbeatMonitor(kHeartbeat);

    ASSERT_TRUE(result.has_value());
    EXPECT_NE(&result.value().Get(), nullptr);
}

TEST_F(HealthMonitorImplTest, SecondTakeOfTheSameMonitorFailsWithAlreadyTaken)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_once");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that taking a heartbeat monitor twice fails with kAlreadyTaken.");

    Create(kHealthyMin, kHealthyMax);
    auto first = monitor_->GetHeartbeatMonitor(kHeartbeat);
    ASSERT_TRUE(first.has_value());

    ExpectError(monitor_->GetHeartbeatMonitor(kHeartbeat), ErrorCode::kAlreadyTaken);
}

TEST_F(HealthMonitorImplTest, TakingOneMonitorDoesNotTakeTheOther)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_once");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that taking one heartbeat monitor leaves the other one available.");

    Create(kHealthyMin, kHealthyMax, true);
    auto first = monitor_->GetHeartbeatMonitor(kHeartbeat);
    ASSERT_TRUE(first.has_value());

    auto second = monitor_->GetHeartbeatMonitor(kSecondHeartbeat);

    ASSERT_TRUE(second.has_value());
    EXPECT_NE(&first.value().Get(), &second.value().Get());
}

TEST_F(HealthMonitorImplTest, UnknownHeartbeatTagFailsWithUnknownTag)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_once");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that GetHeartbeatMonitor with an unconfigured tag fails with kUnknownTag.");

    Create(kHealthyMin, kHealthyMax);

    ExpectError(monitor_->GetHeartbeatMonitor(kUnknown), ErrorCode::kUnknownTag);
}

TEST_F(HealthMonitorImplTest, DeadlineMonitorCanBeTakenOnce)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_once");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that GetDeadlineMonitor returns a configured monitor with its deadline.");

    CreateWithDeadline(0ms, 5000ms);
    ASSERT_NE(monitor_, nullptr);

    auto result = monitor_->GetDeadlineMonitor(kDeadlineMonitor);

    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(result.value()->GetDeadline(kDeadlineA).has_value());
}

TEST_F(HealthMonitorImplTest, SecondTakeOfTheDeadlineMonitorFailsWithAlreadyTaken)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_once");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that taking a deadline monitor twice fails with kAlreadyTaken.");

    CreateWithDeadline(0ms, 5000ms);
    ASSERT_NE(monitor_, nullptr);
    auto first = monitor_->GetDeadlineMonitor(kDeadlineMonitor);
    ASSERT_TRUE(first.has_value());

    ExpectError(monitor_->GetDeadlineMonitor(kDeadlineMonitor), ErrorCode::kAlreadyTaken);
}

TEST_F(HealthMonitorImplTest, DeadlineGetterFailsWithUnknownTagForOtherTags)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_once");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Check that GetDeadlineMonitor fails with kUnknownTag for an unconfigured tag, a heartbeat tag and "
        "a logic tag, and the other getters for a deadline monitor tag.");

    CreateWithDeadline(0ms, 5000ms, true);
    ASSERT_NE(monitor_, nullptr);

    ExpectError(monitor_->GetDeadlineMonitor(kUnknown), ErrorCode::kUnknownTag);
    ExpectError(monitor_->GetDeadlineMonitor(kHeartbeat), ErrorCode::kUnknownTag);
    ExpectError(monitor_->GetDeadlineMonitor(kLogic), ErrorCode::kUnknownTag);
    ExpectError(monitor_->GetHeartbeatMonitor(kDeadlineMonitor), ErrorCode::kUnknownTag);
    ExpectError(monitor_->GetLogicMonitor(kDeadlineMonitor), ErrorCode::kUnknownTag);
}

TEST_F(HealthMonitorImplTest, DeadlineGetterFailsWithUnknownTagWithoutDeadlineMonitors)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_once");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Check that GetDeadlineMonitor fails with kUnknownTag when none is configured, also for a "
        "heartbeat tag.");

    Create(kHealthyMin, kHealthyMax);

    ExpectError(monitor_->GetDeadlineMonitor(kUnknown), ErrorCode::kUnknownTag);
    ExpectError(monitor_->GetDeadlineMonitor(kHeartbeat), ErrorCode::kUnknownTag);
}

TEST_F(HealthMonitorImplTest, StartFailsWithNotTakenWhileTheDeadlineMonitorIsUntaken)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_once");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description",
        "Check that Start fails with kNotTaken without connecting while only the deadline monitor is "
        "untaken.");

    CreateWithDeadline(0ms, 5000ms);
    ASSERT_NE(monitor_, nullptr);
    auto heartbeat = monitor_->GetHeartbeatMonitor(kHeartbeat);
    ASSERT_TRUE(heartbeat.has_value());

    // The strict mock fails the test if Start connects.
    ExpectError(monitor_->Start(), ErrorCode::kNotTaken);
}

TEST_F(HealthMonitorImplTest, StartSucceedsWithUntakenDeadlinesOfATakenDeadlineMonitor)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_once");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description",
        "Check that Start connects when every monitor is taken although no deadline of the deadline "
        "monitor is.");

    CreateWithDeadline(0ms, 5000ms);
    ASSERT_NE(monitor_, nullptr);
    ExpectConnectAndNotify();
    auto heartbeat = monitor_->GetHeartbeatMonitor(kHeartbeat);
    ASSERT_TRUE(heartbeat.has_value());
    auto deadline_monitor = monitor_->GetDeadlineMonitor(kDeadlineMonitor);
    ASSERT_TRUE(deadline_monitor.has_value());

    EXPECT_TRUE(monitor_->Start().has_value());
}

TEST_F(HealthMonitorImplTest, DeadlineRunningPastItsMaximumStopsTheAliveNotifications)
{
    RecordProperty(
        "PartiallyVerifies", "comp_req__health_monitor__alive_withhold, comp_req__health_monitor__dl_no_stop");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description",
        "Check that the worker notifies alive while the deadline is stopped and stops after the started "
        "deadline passed its maximum.");

    CreateWithDeadline(0ms, 30ms);
    ASSERT_NE(monitor_, nullptr);
    EXPECT_CALL(*client_, Connect()).WillOnce(Invoke(&Success));
    EXPECT_CALL(*client_, NotifyAlive()).Times(AnyNumber()).WillRepeatedly(Invoke([this] {
        ++notifications_;
    }));
    auto heartbeat = monitor_->GetHeartbeatMonitor(kHeartbeat);
    ASSERT_TRUE(heartbeat.has_value());
    auto deadline_monitor = monitor_->GetDeadlineMonitor(kDeadlineMonitor);
    ASSERT_TRUE(deadline_monitor.has_value());
    auto deadline = deadline_monitor.value()->GetDeadline(kDeadlineA);
    ASSERT_TRUE(deadline.has_value());
    ASSERT_TRUE(monitor_->Start().has_value());
    ASSERT_TRUE(WaitFor([&] {
        return notifications_.load() >= 1;
    }));

    auto handle = deadline.value()->Start();
    ASSERT_TRUE(handle.has_value());

    // The worker counts as stopped once the notifications stay unchanged for five internal cycles.
    int last_count{-1};
    auto last_change = std::chrono::steady_clock::now();
    EXPECT_TRUE(WaitFor(
        [&] {
            const int count{notifications_.load()};
            const auto now = std::chrono::steady_clock::now();
            if (count != last_count)
            {
                last_count = count;
                last_change = now;
            }
            return (now - last_change >= 5 * kInternalCycle);
        },
        1s));
}

TEST_F(HealthMonitorImplTest, LogicMonitorCanBeTakenOnce)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_once");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that GetLogicMonitor returns a configured monitor in its initial state.");

    CreateWithLogic();

    auto result = monitor_->GetLogicMonitor(kLogic);

    ASSERT_TRUE(result.has_value());
    const auto state = result.value()->State();
    ASSERT_TRUE(state.has_value());
    EXPECT_EQ(state.value(), kStateA);
}

TEST_F(HealthMonitorImplTest, SecondTakeOfTheLogicMonitorFailsWithAlreadyTaken)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_once");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that taking a logic monitor twice fails with kAlreadyTaken.");

    CreateWithLogic();
    auto first = monitor_->GetLogicMonitor(kLogic);
    ASSERT_TRUE(first.has_value());

    ExpectError(monitor_->GetLogicMonitor(kLogic), ErrorCode::kAlreadyTaken);
}

TEST_F(HealthMonitorImplTest, LogicGetterFailsWithUnknownTagForOtherTags)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_once");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Check that GetLogicMonitor fails with kUnknownTag for an unconfigured tag and a heartbeat tag, "
        "and GetHeartbeatMonitor for a logic tag.");

    CreateWithLogic();

    ExpectError(monitor_->GetLogicMonitor(kUnknown), ErrorCode::kUnknownTag);
    ExpectError(monitor_->GetLogicMonitor(kHeartbeat), ErrorCode::kUnknownTag);
    ExpectError(monitor_->GetHeartbeatMonitor(kLogic), ErrorCode::kUnknownTag);
}

TEST_F(HealthMonitorImplTest, StartFailsWithNotTakenWhileTheLogicMonitorIsUntaken)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_once");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description",
        "Check that Start fails with kNotTaken without connecting while only the logic monitor is "
        "untaken.");

    CreateWithLogic();
    auto heartbeat = monitor_->GetHeartbeatMonitor(kHeartbeat);
    ASSERT_TRUE(heartbeat.has_value());

    // The strict mock fails the test if Start connects.
    ExpectError(monitor_->Start(), ErrorCode::kNotTaken);
}

TEST_F(HealthMonitorImplTest, InvalidLogicTransitionStopsTheAliveNotifications)
{
    RecordProperty(
        "PartiallyVerifies", "comp_req__health_monitor__alive_withhold, comp_req__health_monitor__lg_invalid_trans");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description",
        "Check that the worker notifies alive while the logic monitor is healthy and stops after an "
        "invalid transition.");

    CreateWithLogic();
    EXPECT_CALL(*client_, Connect()).WillOnce(Invoke(&Success));
    EXPECT_CALL(*client_, NotifyAlive()).Times(AnyNumber()).WillRepeatedly(Invoke([this] {
        ++notifications_;
    }));
    auto heartbeat = monitor_->GetHeartbeatMonitor(kHeartbeat);
    ASSERT_TRUE(heartbeat.has_value());
    auto logic = monitor_->GetLogicMonitor(kLogic);
    ASSERT_TRUE(logic.has_value());
    ASSERT_TRUE(monitor_->Start().has_value());
    ASSERT_TRUE(WaitFor([&] {
        return notifications_.load() >= 1;
    }));

    ExpectError(logic.value()->Transition(kStateOther), ErrorCode::kInvalidTransition);

    // The worker counts as stopped once the notifications stay unchanged for five internal cycles.
    int last_count{-1};
    auto last_change = std::chrono::steady_clock::now();
    EXPECT_TRUE(WaitFor(
        [&] {
            const int count{notifications_.load()};
            const auto now = std::chrono::steady_clock::now();
            if (count != last_count)
            {
                last_count = count;
                last_change = now;
            }
            return (now - last_change >= 5 * kInternalCycle);
        },
        1s));
}

TEST_F(HealthMonitorImplTest, StartFailsWithNotTakenWhileAMonitorIsUntaken)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_once");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description", "Check that Start fails with kNotTaken without connecting while one monitor is untaken.");

    Create(kHealthyMin, kHealthyMax, true);
    auto first = monitor_->GetHeartbeatMonitor(kHeartbeat);
    ASSERT_TRUE(first.has_value());

    // The strict mock fails the test if Start connects.
    ExpectError(monitor_->Start(), ErrorCode::kNotTaken);
}

TEST_F(HealthMonitorImplTest, StartSucceedsOnceEveryMonitorIsTakenAndNotifiesAlive)
{
    RecordProperty(
        "PartiallyVerifies", "comp_req__health_monitor__monitor_once, comp_req__health_monitor__alive_notify");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty("Description", "Check that Start connects once and the worker then notifies alive.");

    Create(kHealthyMin, kHealthyMax);
    EXPECT_CALL(*client_, Connect()).WillOnce(Invoke(&Success));
    EXPECT_CALL(*client_, NotifyAlive()).Times(AnyNumber()).WillRepeatedly(Invoke([this] {
        ++notifications_;
    }));
    auto taken = monitor_->GetHeartbeatMonitor(kHeartbeat);
    ASSERT_TRUE(taken.has_value());

    ASSERT_TRUE(monitor_->Start().has_value());

    EXPECT_TRUE(WaitFor([&] {
        return notifications_.load() >= 1;
    }));
}

TEST_F(HealthMonitorImplTest, StartLogsBeforeTheWorkerStarts)
{
    RecordProperty(
        "PartiallyVerifies", "comp_req__health_monitor__detect_latency, comp_req__health_monitor__alive_notify");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "Check that Start logs the start of the worker on the calling thread before the worker exists, so a "
        "blocked log backend delays only Start.");

    Create(kHealthyMin, kHealthyMax);
    EXPECT_CALL(*client_, Connect()).WillOnce(Invoke(&Success));
    EXPECT_CALL(*client_, NotifyAlive()).Times(AnyNumber()).WillRepeatedly(Invoke([this] {
        ++notifications_;
    }));
    auto taken = monitor_->GetHeartbeatMonitor(kHeartbeat);
    ASSERT_TRUE(taken.has_value());
    const std::thread::id test_thread{std::this_thread::get_id()};
    std::atomic<bool> recorded{false};
    std::atomic<bool> logged_on_caller{false};
    std::atomic<int> notifications_during_log{-1};
    ::testing::NiceMock<score::mw::log::RecorderMock> recorder;
    ON_CALL(recorder, StartRecord(::testing::_, score::mw::log::LogLevel::kInfo))
        .WillByDefault([this, test_thread, &recorded, &logged_on_caller, &notifications_during_log](
                           const std::string_view, const score::mw::log::LogLevel) {
            if (!recorded.exchange(true))
            {
                logged_on_caller = (std::this_thread::get_id() == test_thread);
                // Long enough for several supervisor cycles, so a worker that already ran would notify meanwhile.
                std::this_thread::sleep_for(std::chrono::milliseconds{100});
                notifications_during_log = notifications_.load();
            }

            return score::cpp::optional<score::mw::log::SlotHandle>{};
        });
    // Installed before the worker starts and removed after it is joined, so the worker never sees the switch.
    const ScopedLogRecorder scoped_recorder{recorder};
    // Declared after the recorder, so the worker is joined first also when an assertion returns early.
    const std::unique_ptr<HealthMonitorImpl> monitor{std::move(monitor_)};

    ASSERT_TRUE(monitor->Start().has_value());

    EXPECT_TRUE(recorded);
    EXPECT_TRUE(logged_on_caller);
    EXPECT_EQ(notifications_during_log, 0);
}

TEST_F(HealthMonitorImplTest, SecondStartFailsWithAlreadyStarted)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_once");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty("Description", "Check that Start after a successful Start fails with kAlreadyStarted.");

    Create(kHealthyMin, kHealthyMax);
    ExpectConnectAndNotify();
    auto taken = monitor_->GetHeartbeatMonitor(kHeartbeat);
    ASSERT_TRUE(taken.has_value());
    ASSERT_TRUE(monitor_->Start().has_value());

    ExpectError(monitor_->Start(), ErrorCode::kAlreadyStarted);
}

TEST_F(HealthMonitorImplTest, GettersFailWithAlreadyStartedAfterStart)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_once");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty("Description", "Check that every getter fails with kAlreadyStarted after Start, whatever the tag.");

    Create(kHealthyMin, kHealthyMax);
    ExpectConnectAndNotify();
    auto taken = monitor_->GetHeartbeatMonitor(kHeartbeat);
    ASSERT_TRUE(taken.has_value());
    ASSERT_TRUE(monitor_->Start().has_value());

    ExpectError(monitor_->GetHeartbeatMonitor(kHeartbeat), ErrorCode::kAlreadyStarted);
    ExpectError(monitor_->GetHeartbeatMonitor(kUnknown), ErrorCode::kAlreadyStarted);
    ExpectError(monitor_->GetDeadlineMonitor(kUnknown), ErrorCode::kAlreadyStarted);
    ExpectError(monitor_->GetLogicMonitor(kUnknown), ErrorCode::kAlreadyStarted);
}

TEST_F(HealthMonitorImplTest, GettersAndStartFailWithAlreadyStartedAfterTheWorkerStoppedOnAFailure)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_once");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description",
        "Check that a health monitor whose worker stopped on a failure still reports kAlreadyStarted and "
        "does not restart.");

    Create(kShortMin, kShortMax);
    EXPECT_CALL(*client_, Connect()).WillOnce(Invoke(&Success));
    EXPECT_CALL(*client_, NotifyAlive()).Times(AnyNumber()).WillRepeatedly(Invoke([this] {
        ++notifications_;
    }));
    auto taken = monitor_->GetHeartbeatMonitor(kHeartbeat);
    ASSERT_TRUE(taken.has_value());
    ASSERT_TRUE(monitor_->Start().has_value());

    // The monitor never beats, so the worker fails once the range maximum passes.
    // The worker counts as stopped once the notifications stay unchanged for five internal cycles.
    int last_count{-1};
    auto last_change = std::chrono::steady_clock::now();
    const auto stopped = WaitFor([&] {
        const int count{notifications_.load()};
        const auto now = std::chrono::steady_clock::now();
        if (count != last_count)
        {
            last_count = count;
            last_change = now;
        }
        return (count > 0) && (now - last_change >= 5 * kInternalCycle);
    });
    ASSERT_TRUE(stopped);

    ExpectError(monitor_->GetHeartbeatMonitor(kHeartbeat), ErrorCode::kAlreadyStarted);
    ExpectError(monitor_->GetDeadlineMonitor(kHeartbeat), ErrorCode::kAlreadyStarted);
    ExpectError(monitor_->GetLogicMonitor(kHeartbeat), ErrorCode::kAlreadyStarted);
    ExpectError(monitor_->Start(), ErrorCode::kAlreadyStarted);
}

TEST_F(HealthMonitorImplTest, ConnectFailureReturnsSupervisorUnavailableAndAllowsANewStart)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__fail_silent");
    RecordProperty("TestType", "fault-injection");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "Check that a failing Connect makes Start return kSupervisorUnavailable without a worker and that a "
        "second Start succeeds.");

    Create(kHealthyMin, kHealthyMax);
    const InSequence sequence;
    EXPECT_CALL(*client_, Connect()).WillOnce(Invoke([] {
        return score::Result<void>{score::MakeUnexpected(ErrorCode::kSupervisorUnavailable)};
    }));
    EXPECT_CALL(*client_, Connect()).WillOnce(Invoke(&Success));
    // The strict mock fails the test if a worker notifies alive before the second Connect.
    EXPECT_CALL(*client_, NotifyAlive()).Times(AnyNumber());
    auto taken = monitor_->GetHeartbeatMonitor(kHeartbeat);
    ASSERT_TRUE(taken.has_value());

    ExpectError(monitor_->Start(), ErrorCode::kSupervisorUnavailable);

    EXPECT_TRUE(monitor_->Start().has_value());
}

TEST_F(HealthMonitorImplTest, TakenMonitorAcceptsHeartbeatsAfterTheHealthMonitorIsDestroyed)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__concurrency");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Check that a taken heartbeat monitor stays usable after the health monitor stopped its worker and "
        "was destroyed.");

    Create(kHealthyMin, kHealthyMax);
    ExpectConnectAndNotify();
    auto result = monitor_->GetHeartbeatMonitor(kHeartbeat);
    ASSERT_TRUE(result.has_value());
    auto taken = std::move(result).value();
    ASSERT_TRUE(monitor_->Start().has_value());

    monitor_.reset();

    taken->Heartbeat();
    taken->Heartbeat();
}

TEST_F(HealthMonitorImplTest, TakenLogicMonitorTransitionsAfterTheHealthMonitorIsDestroyed)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__concurrency");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Check that a taken logic monitor stays usable after the health monitor stopped its worker and "
        "was destroyed.");

    CreateWithLogic();
    ExpectConnectAndNotify();
    auto heartbeat = monitor_->GetHeartbeatMonitor(kHeartbeat);
    ASSERT_TRUE(heartbeat.has_value());
    auto result = monitor_->GetLogicMonitor(kLogic);
    ASSERT_TRUE(result.has_value());
    auto taken = std::move(result).value();
    ASSERT_TRUE(monitor_->Start().has_value());

    monitor_.reset();

    const auto transition = taken->Transition(kStateB);
    ASSERT_TRUE(transition.has_value());
    EXPECT_EQ(transition.value(), kStateB);
}

TEST_F(HealthMonitorImplTest, TakenDeadlineMonitorAndDeadlineWorkAfterTheHealthMonitorIsDestroyed)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__concurrency");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Check that a taken deadline monitor and a deadline taken from it stay usable after the health "
        "monitor stopped its worker and was destroyed.");

    CreateWithDeadline(0ms, 5000ms);
    ASSERT_NE(monitor_, nullptr);
    ExpectConnectAndNotify();
    auto heartbeat = monitor_->GetHeartbeatMonitor(kHeartbeat);
    ASSERT_TRUE(heartbeat.has_value());
    auto result = monitor_->GetDeadlineMonitor(kDeadlineMonitor);
    ASSERT_TRUE(result.has_value());
    auto taken = std::move(result).value();
    auto deadline_before = taken->GetDeadline(kDeadlineA);
    ASSERT_TRUE(deadline_before.has_value());
    ASSERT_TRUE(monitor_->Start().has_value());

    monitor_.reset();

    ExpectError(taken->GetDeadline(kDeadlineA), ErrorCode::kAlreadyTaken);
    auto handle = deadline_before.value()->Start();
    ASSERT_TRUE(handle.has_value());
    handle.value().Stop();
    EXPECT_TRUE(deadline_before.value()->Start().has_value());
}

TEST_F(HealthMonitorImplTest, TagsOfATakenMonitorStayValidAfterTheHealthMonitorIsDestroyed)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__state_id, comp_req__health_monitor__concurrency");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Check that a taken logic monitor still matches its state tags after the configuration text is gone and "
        "the health monitor is destroyed.");

    {
        const std::string first{"logic-state-first-from-file"};
        const std::string second{"logic-state-second-from-file"};
        HealthMonitorImpl::Config config{ConfigWithDeadline(0ms, 5000ms, true)};
        config.logic_monitors.front().initial_state = StateTag{first};
        config.logic_monitors.front().states = {
            StateNode{StateTag{first}, {StateTag{second}}}, StateNode{StateTag{second}, {StateTag{first}}}};
        CreateFrom(config);
    }
    ExpectConnectAndNotify();
    auto heartbeat = monitor_->GetHeartbeatMonitor(kHeartbeat);
    auto deadline_monitor = monitor_->GetDeadlineMonitor(kDeadlineMonitor);
    auto result = monitor_->GetLogicMonitor(kLogic);
    ASSERT_TRUE(heartbeat.has_value());
    ASSERT_TRUE(deadline_monitor.has_value());
    ASSERT_TRUE(result.has_value());
    auto taken = std::move(result).value();
    ASSERT_TRUE(monitor_->Start().has_value());

    monitor_.reset();

    const auto transition = taken->Transition(StateTag{"logic-state-second-from-file"});
    ASSERT_TRUE(transition.has_value());
    EXPECT_EQ(transition.value(), StateTag{"logic-state-second-from-file"});
    const auto state = taken->State();
    ASSERT_TRUE(state.has_value());
    EXPECT_EQ(state.value(), StateTag{"logic-state-second-from-file"});
}
