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

#include "score/health_monitor/health_monitor_builder.h"

#include "score/health_monitor/error.h"
#include "score/health_monitor/src/cpp/internal/test_helpers.h"

#include <gtest/gtest.h>

#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>
#include <array>
#include <chrono>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <initializer_list>
#include <ratio>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

using namespace score::health_monitor;
using namespace score::health_monitor::details;
using namespace std::chrono_literals;

namespace
{

const MonitorTag kHeartbeat{"heartbeat"};
const MonitorTag kOtherHeartbeat{"other_heartbeat"};
const MonitorTag kDeadline{"deadline"};
const MonitorTag kOtherDeadline{"other_deadline"};
const MonitorTag kLogic{"logic"};
const DeadlineTag kDeadlineA{"deadline_a"};
const DeadlineTag kDeadlineB{"deadline_b"};

// Valid for the default internal processing cycle of 100 ms.
const TimeRange kRange{MakeRange(100ms, 200ms)};

DeadlineMonitorBuilder OneDeadline()
{
    return DeadlineMonitorBuilder{}.AddDeadline(kDeadlineA, kRange);
}

HealthMonitorBuilder OneHeartbeat()
{
    return HealthMonitorBuilder{}.AddHeartbeatMonitor(kHeartbeat, HeartbeatMonitorBuilder{kRange});
}

LogicMonitorBuilder TwoStateLogic()
{
    const std::array<StateTagView, 1> from_a{{StateTagView{"b"}}};
    const std::array<StateTagView, 1> from_b{{StateTagView{"a"}}};
    return LogicMonitorBuilder{StateTagView{"a"}}
        .AddState(StateTagView{"a"}, from_a)
        .AddState(StateTagView{"b"}, from_b);
}

HealthMonitorBuilder WithCycles(const std::chrono::milliseconds internal, const std::chrono::milliseconds supervisor)
{
    return OneHeartbeat().WithInternalProcessingCycle(internal).WithSupervisorApiCycle(supervisor);
}

HealthMonitorBuilder WithThreadParameters(ThreadParameters&& parameters)
{
    return OneHeartbeat().WithThreadParameters(std::move(parameters));
}

}  // namespace

TEST(HealthMonitorBuilderTest, BuildsWithOneHeartbeatMonitor)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that the default cycles and one heartbeat monitor build a health monitor.");

    auto result = OneHeartbeat().Build();

    ASSERT_TRUE(result.has_value());
    EXPECT_NE(result.value(), nullptr);
}

TEST(HealthMonitorBuilderTest, AcceptsSupervisorCycleEqualToInternalCycle)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that a supervisor cycle equal to the internal cycle is accepted.");

    EXPECT_TRUE(WithCycles(100ms, 100ms).Build().has_value());
}

TEST(HealthMonitorBuilderTest, AcceptsSupervisorCycleTwiceTheInternalCycle)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that a supervisor cycle twice the internal cycle is accepted.");

    EXPECT_TRUE(WithCycles(100ms, 200ms).Build().has_value());
}

TEST(HealthMonitorBuilderTest, CyclesHaveAGranularityOfOneMillisecond)
{
    RecordProperty(
        "PartiallyVerifies",
        "comp_req__health_monitor__time_granularity, comp_req__health_monitor__cfg_cycle_multiple");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty(
        "Description", "Check that cycles of 1 ms and 3 ms are accepted, and that 3 ms is no multiple of 2 ms.");

    EXPECT_TRUE(WithCycles(1ms, 1ms).Build().has_value());
    EXPECT_TRUE(WithCycles(1ms, 3ms).Build().has_value());
    ExpectError(WithCycles(2ms, 3ms).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, RejectsSupervisorCycleThatIsNoMultipleOfInternalCycle)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty(
        "Description",
        "Check that a supervisor cycle of 123 ms with an internal cycle of 100 ms fails with kInvalidArgument.");

    ExpectError(WithCycles(100ms, 123ms).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, RejectsSupervisorCycleShorterThanInternalCycle)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty(
        "Description", "Check that a supervisor cycle below the internal cycle fails with kInvalidArgument.");

    ExpectError(WithCycles(100ms, 50ms).Build(), ErrorCode::kInvalidArgument);
}

template <typename Duration, typename = void>
struct AcceptsInternalCycle : std::false_type
{
};

template <typename Duration>
struct AcceptsInternalCycle<
    Duration,
    std::void_t<decltype(std::declval<HealthMonitorBuilder>().WithInternalProcessingCycle(std::declval<Duration>()))>>
    : std::true_type
{
};

template <typename Duration, typename = void>
struct AcceptsSupervisorCycle : std::false_type
{
};

template <typename Duration>
struct AcceptsSupervisorCycle<
    Duration,
    std::void_t<decltype(std::declval<HealthMonitorBuilder>().WithSupervisorApiCycle(std::declval<Duration>()))>>
    : std::true_type
{
};

TEST(HealthMonitorBuilderTest, SubMillisecondCyclesDoNotCompile)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_sub_ms");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Check that the cycle setters do not take microseconds or fractional milliseconds, so a cycle that is not a "
        "whole number of milliseconds is rejected at compile time instead of being truncated.");

    using FractionalMilliseconds = std::chrono::duration<double, std::milli>;
    static_assert(AcceptsInternalCycle<std::chrono::milliseconds>::value, "Whole milliseconds must be accepted.");
    static_assert(AcceptsSupervisorCycle<std::chrono::milliseconds>::value, "Whole milliseconds must be accepted.");
    static_assert(!AcceptsInternalCycle<std::chrono::microseconds>::value, "Microseconds must be rejected.");
    static_assert(!AcceptsSupervisorCycle<std::chrono::microseconds>::value, "Microseconds must be rejected.");
    static_assert(!AcceptsInternalCycle<FractionalMilliseconds>::value, "Fractional milliseconds must be rejected.");
    static_assert(!AcceptsSupervisorCycle<FractionalMilliseconds>::value, "Fractional milliseconds must be rejected.");
}

TEST(HealthMonitorBuilderTest, RejectsZeroInternalCycle)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that an internal cycle of zero fails with kInvalidArgument.");

    ExpectError(WithCycles(0ms, 100ms).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, RejectsNegativeInternalCycle)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that a negative internal cycle fails with kInvalidArgument.");

    ExpectError(WithCycles(-100ms, 100ms).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, RejectsZeroSupervisorCycle)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that a supervisor cycle of zero fails with kInvalidArgument.");

    ExpectError(WithCycles(100ms, 0ms).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, RejectsNegativeSupervisorCycle)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that a negative supervisor cycle fails with kInvalidArgument.");

    ExpectError(WithCycles(100ms, -100ms).Build(), ErrorCode::kInvalidArgument);
}

namespace
{

/// @brief Longest cycle that `std::chrono::steady_clock::duration` holds.
const std::chrono::milliseconds kClockLimit{
    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::duration::max())};

/// @brief One heartbeat monitor whose range passes the heartbeat check for an internal cycle of `cycle`.
HealthMonitorBuilder WithLongCycles(const std::chrono::milliseconds cycle)
{
    return HealthMonitorBuilder{}
        .AddHeartbeatMonitor(kHeartbeat, HeartbeatMonitorBuilder{MakeRange(cycle, cycle)})
        .WithInternalProcessingCycle(cycle)
        .WithSupervisorApiCycle(cycle);
}

}  // namespace

TEST(HealthMonitorBuilderTest, RejectsSupervisorCycleBeyondTheClockRange)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty(
        "Description",
        "Check that the longest millisecond supervisor cycle with an internal cycle of 1 ms fails with "
        "kInvalidArgument.");

    ExpectError(WithCycles(1ms, std::chrono::milliseconds::max()).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, RejectsInternalCycleBeyondTheClockRange)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty(
        "Description", "Check that cycles 1 ms longer than the steady clock holds fail with kInvalidArgument.");

    ExpectError(WithLongCycles(kClockLimit + 1ms).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, AcceptsCyclesAtTheClockLimit)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that cycles of the longest duration the steady clock holds are accepted.");

    EXPECT_TRUE(WithLongCycles(kClockLimit).Build().has_value());
}

TEST(HealthMonitorBuilderTest, RejectsBuildWithoutMonitors)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_no_monitor");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty("Description", "Check that a builder without any monitor fails with kNoMonitors.");

    ExpectError(HealthMonitorBuilder{}.Build(), ErrorCode::kNoMonitors);
}

TEST(HealthMonitorBuilderTest, CycleErrorComesBeforeNoMonitors)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty("Description", "Check that an invalid cycle is reported before a missing monitor.");

    ExpectError(HealthMonitorBuilder{}.WithInternalProcessingCycle(0ms).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, RejectsRepeatedHeartbeatTag)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that two heartbeat monitors with the same tag fail with kInvalidArgument.");

    auto builder = OneHeartbeat().AddHeartbeatMonitor(kHeartbeat, HeartbeatMonitorBuilder{kRange});

    ExpectError(std::move(builder).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, RejectsRepeatedHeartbeatTagWithAnotherTagBetween)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description", "Check that a repeated heartbeat tag with another monitor between fails with kInvalidArgument.");

    auto builder = OneHeartbeat()
                       .AddHeartbeatMonitor(kOtherHeartbeat, HeartbeatMonitorBuilder{kRange})
                       .AddHeartbeatMonitor(kHeartbeat, HeartbeatMonitorBuilder{kRange});

    ExpectError(std::move(builder).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, AcceptsDistinctHeartbeatTags)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that two heartbeat monitors with different tags build a health monitor.");

    auto builder = OneHeartbeat().AddHeartbeatMonitor(kOtherHeartbeat, HeartbeatMonitorBuilder{kRange});

    EXPECT_TRUE(std::move(builder).Build().has_value());
}

TEST(HealthMonitorBuilderTest, BuildsWithOneDeadlineMonitor)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_no_monitor");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty("Description", "Check that a heartbeat monitor and a deadline monitor with one deadline build.");

    auto result = OneHeartbeat().AddDeadlineMonitor(kDeadline, OneDeadline()).Build();

    ASSERT_TRUE(result.has_value());
    EXPECT_NE(result.value(), nullptr);
}

TEST(HealthMonitorBuilderTest, BuildsWithOneLogicMonitor)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_no_monitor");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty("Description", "Check that a logic monitor alone counts as a monitor and builds a health monitor.");

    auto result = HealthMonitorBuilder{}.AddLogicMonitor(kLogic, TwoStateLogic()).Build();

    ASSERT_TRUE(result.has_value());
    EXPECT_NE(result.value(), nullptr);
}

TEST(HealthMonitorBuilderTest, LogicGraphErrorPropagates)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__lg_cfg_undef_target");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description", "Check that a logic state that lists an undefined target fails with kInvalidArgument.");

    const std::array<StateTagView, 1> allowed{{StateTagView{"missing"}}};
    auto builder = HealthMonitorBuilder{}.AddLogicMonitor(
        kLogic, LogicMonitorBuilder{StateTagView{"a"}}.AddState(StateTagView{"a"}, allowed));

    ExpectError(std::move(builder).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, AcceptsHeartbeatAndLogicMonitorWithDistinctTags)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that a heartbeat monitor and a logic monitor with different tags build.");

    auto builder = OneHeartbeat().AddLogicMonitor(kLogic, TwoStateLogic());

    EXPECT_TRUE(std::move(builder).Build().has_value());
}

TEST(HealthMonitorBuilderTest, RejectsLogicMonitorWithTheTagOfAHeartbeatMonitor)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description", "Check that a heartbeat and a logic monitor with one tag fail with kInvalidArgument.");

    auto builder = OneHeartbeat().AddLogicMonitor(kHeartbeat, TwoStateLogic());

    ExpectError(std::move(builder).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, RejectsRepeatedLogicTag)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that two logic monitors with the same tag fail with kInvalidArgument.");

    auto builder =
        HealthMonitorBuilder{}.AddLogicMonitor(kLogic, TwoStateLogic()).AddLogicMonitor(kLogic, TwoStateLogic());

    ExpectError(std::move(builder).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, LogicMonitorKeepsACopyOfTheAllowedStates)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__lg_invalid_trans");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description", "Check that an allowed transition works although the array given to AddState is gone at Build.");

    auto builder = [] {
        const std::array<StateTagView, 1> from_a{{StateTagView{"b"}}};
        const std::array<StateTagView, 1> from_b{{StateTagView{"a"}}};
        return HealthMonitorBuilder{}.AddLogicMonitor(
            kLogic,
            LogicMonitorBuilder{StateTagView{"a"}}
                .AddState(StateTagView{"a"}, from_a)
                .AddState(StateTagView{"b"}, from_b));
    }();
    auto health_monitor = std::move(builder).Build();
    ASSERT_TRUE(health_monitor.has_value());
    auto logic = health_monitor.value()->GetLogicMonitor(kLogic);
    ASSERT_TRUE(logic.has_value());

    const auto transition = logic.value()->Transition(StateTagView{"b"});

    ASSERT_TRUE(transition.has_value());
    EXPECT_EQ(transition.value(), StateTag{"b"});
}

TEST(HealthMonitorBuilderTest, DeadlineMonitorAloneCountsAsAMonitor)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_no_monitor");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description", "Check that a deadline monitor with one deadline alone counts as a monitor and builds.");

    auto result = HealthMonitorBuilder{}.AddDeadlineMonitor(kDeadline, OneDeadline()).Build();

    ASSERT_TRUE(result.has_value());
    EXPECT_NE(result.value(), nullptr);
}

TEST(HealthMonitorBuilderTest, RejectsDeadlineMonitorWithoutDeadlines)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__dl_cfg");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that a deadline monitor without a deadline fails with kInvalidArgument.");

    auto builder = OneHeartbeat().AddDeadlineMonitor(kDeadline, DeadlineMonitorBuilder{});

    ExpectError(std::move(builder).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, RejectsDeadlineMonitorWithoutDeadlinesAlone)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__dl_cfg");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Check that a deadline monitor without a deadline fails with kInvalidArgument and not "
        "kNoMonitors.");

    auto builder = HealthMonitorBuilder{}.AddDeadlineMonitor(kDeadline, DeadlineMonitorBuilder{});

    ExpectError(std::move(builder).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, RejectsRepeatedDeadlineTag)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__deadline_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description", "Check that two deadlines with the same tag in one monitor fail with kInvalidArgument.");

    auto builder = HealthMonitorBuilder{}.AddDeadlineMonitor(
        kDeadline, DeadlineMonitorBuilder{}.AddDeadline(kDeadlineA, kRange).AddDeadline(kDeadlineA, kRange));

    ExpectError(std::move(builder).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, AcceptsDistinctDeadlineTags)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__deadline_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that two deadlines with different tags in one monitor build.");

    auto builder = HealthMonitorBuilder{}.AddDeadlineMonitor(
        kDeadline, DeadlineMonitorBuilder{}.AddDeadline(kDeadlineA, kRange).AddDeadline(kDeadlineB, kRange));

    EXPECT_TRUE(std::move(builder).Build().has_value());
}

TEST(HealthMonitorBuilderTest, BuiltDeadlineMonitorHandsOutEachAddedDeadline)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__deadline_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description", "Check that the built deadline monitor hands out each added deadline and no other deadline.");

    auto result =
        HealthMonitorBuilder{}
            .AddDeadlineMonitor(
                kDeadline, DeadlineMonitorBuilder{}.AddDeadline(kDeadlineA, kRange).AddDeadline(kDeadlineB, kRange))
            .Build();
    ASSERT_TRUE(result.has_value());
    auto deadline_monitor = result.value()->GetDeadlineMonitor(kDeadline);
    ASSERT_TRUE(deadline_monitor.has_value());

    EXPECT_TRUE(deadline_monitor.value()->GetDeadline(kDeadlineA).has_value());
    EXPECT_TRUE(deadline_monitor.value()->GetDeadline(kDeadlineB).has_value());
    ExpectError(deadline_monitor.value()->GetDeadline(DeadlineTagView{"unknown"}), ErrorCode::kUnknownTag);
}

TEST(HealthMonitorBuilderTest, RejectsDeadlineMonitorWithTheTagOfAHeartbeatMonitor)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description", "Check that a heartbeat and a deadline monitor with one tag fail with kInvalidArgument.");

    auto builder = OneHeartbeat().AddDeadlineMonitor(kHeartbeat, OneDeadline());

    ExpectError(std::move(builder).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, RejectsDeadlineMonitorWithTheTagOfALogicMonitor)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that a logic and a deadline monitor with one tag fail with kInvalidArgument.");

    auto builder =
        HealthMonitorBuilder{}.AddLogicMonitor(kLogic, TwoStateLogic()).AddDeadlineMonitor(kLogic, OneDeadline());

    ExpectError(std::move(builder).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, RejectsRepeatedDeadlineMonitorTag)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that two deadline monitors with the same tag fail with kInvalidArgument.");

    auto builder = HealthMonitorBuilder{}
                       .AddDeadlineMonitor(kDeadline, OneDeadline())
                       .AddDeadlineMonitor(kDeadline, OneDeadline());

    ExpectError(std::move(builder).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, AcceptsDeadlineHeartbeatAndLogicMonitorWithDistinctTags)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that two deadline monitors, a heartbeat and a logic monitor build.");

    auto builder = OneHeartbeat()
                       .AddLogicMonitor(kLogic, TwoStateLogic())
                       .AddDeadlineMonitor(kDeadline, OneDeadline())
                       .AddDeadlineMonitor(kOtherDeadline, OneDeadline());

    EXPECT_TRUE(std::move(builder).Build().has_value());
}

TEST(HealthMonitorBuilderTest, HeartbeatRangeErrorPropagates)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__hb_cfg");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Check that a heartbeat range whose minimum is too short for the internal cycle fails with kInvalidArgument.");

    // 2 * 10 ms does not exceed the default internal cycle of 100 ms.
    auto builder =
        HealthMonitorBuilder{}.AddHeartbeatMonitor(kHeartbeat, HeartbeatMonitorBuilder{MakeRange(10ms, 20ms)});

    ExpectError(std::move(builder).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderThreadParametersTest, AcceptsFifoPriorityAtMinimum)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that the lowest FIFO priority is accepted.");

    const std::int32_t priority{SchedulerPolicyPriorityMin(SchedulerPolicy::kFifo)};

    EXPECT_TRUE(WithThreadParameters(ThreadParameters{}.WithSchedulerParameters({SchedulerPolicy::kFifo, priority}))
                    .Build()
                    .has_value());
}

TEST(HealthMonitorBuilderThreadParametersTest, AcceptsFifoPriorityAtMaximum)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that the highest FIFO priority is accepted.");

    const std::int32_t priority{SchedulerPolicyPriorityMax(SchedulerPolicy::kFifo)};

    EXPECT_TRUE(WithThreadParameters(ThreadParameters{}.WithSchedulerParameters({SchedulerPolicy::kFifo, priority}))
                    .Build()
                    .has_value());
}

TEST(HealthMonitorBuilderThreadParametersTest, RejectsFifoPriorityBelowMinimum)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that a FIFO priority one below the minimum fails with kInvalidArgument.");

    const std::int32_t priority{SchedulerPolicyPriorityMin(SchedulerPolicy::kFifo) - 1};

    ExpectError(
        WithThreadParameters(ThreadParameters{}.WithSchedulerParameters({SchedulerPolicy::kFifo, priority})).Build(),
        ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderThreadParametersTest, RejectsFifoPriorityAboveMaximum)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that a FIFO priority one above the maximum fails with kInvalidArgument.");

    const std::int32_t priority{SchedulerPolicyPriorityMax(SchedulerPolicy::kFifo) + 1};

    ExpectError(
        WithThreadParameters(ThreadParameters{}.WithSchedulerParameters({SchedulerPolicy::kFifo, priority})).Build(),
        ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderThreadParametersTest, AcceptsStackSizeAtMinimum)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that a stack size of PTHREAD_STACK_MIN is accepted.");

    const auto stack_size = static_cast<std::size_t>(PTHREAD_STACK_MIN);

    EXPECT_TRUE(WithThreadParameters(ThreadParameters{}.WithStackSize(stack_size)).Build().has_value());
}

TEST(HealthMonitorBuilderThreadParametersTest, RejectsStackSizeBelowMinimum)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty(
        "Description", "Check that a stack size one byte below PTHREAD_STACK_MIN fails with kInvalidArgument.");

    const auto stack_size = static_cast<std::size_t>(PTHREAD_STACK_MIN) - 1U;

    ExpectError(
        WithThreadParameters(ThreadParameters{}.WithStackSize(stack_size)).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderThreadParametersTest, AcceptsLastCpuIndex)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that the highest existing CPU index is accepted.");

    const long cpu_count{::sysconf(_SC_NPROCESSORS_ONLN)};
    ASSERT_GT(cpu_count, 0);
    const std::array<std::size_t, 1> cpus{{static_cast<std::size_t>(cpu_count - 1)}};

    EXPECT_TRUE(WithThreadParameters(ThreadParameters{}.WithAffinity(cpus)).Build().has_value());
}

TEST(HealthMonitorBuilderThreadParametersTest, RejectsCpuIndexEqualToCpuCount)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty(
        "Description", "Check that a CPU index equal to the number of online CPUs fails with kInvalidArgument.");

    const long cpu_count{::sysconf(_SC_NPROCESSORS_ONLN)};
    ASSERT_GT(cpu_count, 0);
    const std::array<std::size_t, 1> cpus{{static_cast<std::size_t>(cpu_count)}};

    ExpectError(WithThreadParameters(ThreadParameters{}.WithAffinity(cpus)).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderThreadParametersTest, RejectsOneInvalidCpuAmongValidOnes)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Check that one CPU index beyond the CPU count among valid indices fails with kInvalidArgument.");

    const long cpu_count{::sysconf(_SC_NPROCESSORS_ONLN)};
    ASSERT_GT(cpu_count, 0);
    const std::array<std::size_t, 2> cpus{{0U, static_cast<std::size_t>(cpu_count)}};

    ExpectError(WithThreadParameters(ThreadParameters{}.WithAffinity(cpus)).Build(), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, CopiesEachTagAtItsAddCall)
{
    RecordProperty(
        "PartiallyVerifies",
        "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, "
        "comp_req__health_monitor__state_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Check that the builders copy each tag at its Add call, so tags from one reused buffer are not duplicates. "
        "Check that a lookup by tag finds each monitor, deadline and state after the test overwrites the buffer.");

    // Each Add call gets a view of this one buffer, with the text of that call.
    // A builder that kept the views would read the same text for all tags and report duplicates.
    std::string buffer;
    buffer.reserve(64U);
    const auto view_of = [&buffer](const std::string_view text) {
        buffer.assign(text);
        return std::string_view{buffer};
    };
    const std::array<StateTagView, 1> from_first{{StateTagView{"second state with a long tag"}}};
    const std::array<StateTagView, 1> from_second{{StateTagView{"first state with a long tag"}}};

    auto deadlines =
        DeadlineMonitorBuilder{}.AddDeadline(DeadlineTagView{view_of("first deadline with a long tag")}, kRange);
    deadlines = std::move(deadlines).AddDeadline(DeadlineTagView{view_of("second deadline with a long tag")}, kRange);
    auto states = LogicMonitorBuilder{StateTagView{view_of("first state with a long tag")}};
    states = std::move(states).AddState(StateTagView{view_of("first state with a long tag")}, from_first);
    states = std::move(states).AddState(StateTagView{view_of("second state with a long tag")}, from_second);
    auto builder = HealthMonitorBuilder{}.AddHeartbeatMonitor(
        MonitorTagView{view_of("heartbeat monitor with a long tag")}, HeartbeatMonitorBuilder{kRange});
    builder = std::move(builder).AddDeadlineMonitor(
        MonitorTagView{view_of("deadline monitor with a long tag")}, std::move(deadlines));
    builder =
        std::move(builder).AddLogicMonitor(MonitorTagView{view_of("logic monitor with a long tag")}, std::move(states));

    auto built = std::move(builder).Build();
    ASSERT_TRUE(built.has_value());
    buffer.assign(buffer.size(), 'x');
    HealthMonitor& health_monitor{*built.value()};

    EXPECT_TRUE(health_monitor.GetHeartbeatMonitor(MonitorTagView{"heartbeat monitor with a long tag"}).has_value());
    auto taken_deadline_monitor = health_monitor.GetDeadlineMonitor(MonitorTagView{"deadline monitor with a long tag"});
    ASSERT_TRUE(taken_deadline_monitor.has_value());
    EXPECT_TRUE(
        taken_deadline_monitor.value()->GetDeadline(DeadlineTagView{"first deadline with a long tag"}).has_value());
    EXPECT_TRUE(
        taken_deadline_monitor.value()->GetDeadline(DeadlineTagView{"second deadline with a long tag"}).has_value());
    auto taken_logic_monitor = health_monitor.GetLogicMonitor(MonitorTagView{"logic monitor with a long tag"});
    ASSERT_TRUE(taken_logic_monitor.has_value());
    const auto state = taken_logic_monitor.value()->State();
    ASSERT_TRUE(state.has_value());
    EXPECT_TRUE(state.value() == StateTagView{"first state with a long tag"});
    EXPECT_TRUE(taken_logic_monitor.value()->Transition(StateTagView{"second state with a long tag"}).has_value());
}

namespace
{

/// @brief Minimal configuration file content with one heartbeat monitor "hb".
constexpr std::string_view kMinimalConfiguration{
    R"({"schema_version":1,"heartbeat_monitors":[{"tag":"hb","range":{"min_ms":100,"max_ms":200}}]})"};

/// @brief Records the test properties of a test of the configuration file API, which no requirement covers.
void RecordLoadTest(const std::string& description)
{
    ::testing::Test::RecordProperty("TestType", "interface-test");
    ::testing::Test::RecordProperty("DerivationTechnique", "equivalence-classes");
    ::testing::Test::RecordProperty("Description", description);
}

/// @brief Creates a new empty directory in the test temporary directory and returns its path.
/// The name starts with `prefix` and is different on each call, so the tests can run again in the same directory.
std::string MakeTemporaryDirectory(const std::string& prefix)
{
    std::string path{::testing::TempDir() + prefix + "_XXXXXX"};
    EXPECT_NE(::mkdtemp(path.data()), nullptr);
    return path;
}

/// @brief Makes `directory` the working directory until destroyed, then restores the previous one.
class ScopedWorkingDirectory final
{
  public:
    explicit ScopedWorkingDirectory(const std::string& directory)
    {
        std::array<char, PATH_MAX> previous{};
        EXPECT_NE(::getcwd(previous.data(), previous.size()), nullptr);
        previous_ = previous.data();
        EXPECT_EQ(::chdir(directory.c_str()), 0);
    }
    ScopedWorkingDirectory(const ScopedWorkingDirectory&) = delete;
    ScopedWorkingDirectory(ScopedWorkingDirectory&&) = delete;
    ScopedWorkingDirectory& operator=(const ScopedWorkingDirectory&) = delete;
    ScopedWorkingDirectory& operator=(ScopedWorkingDirectory&&) = delete;
    ~ScopedWorkingDirectory()
    {
        EXPECT_EQ(::chdir(previous_.c_str()), 0);
    }

  private:
    std::string previous_;
};

}  // namespace

TEST(HealthMonitorBuilderTest, LoadReadsGivenFile)
{
    RecordLoadTest("Check that Load(file_name) creates the health monitor from that file.");
    const std::string path{::testing::TempDir() + "given_hmon_config.json"};
    std::ofstream{path, std::ios::trunc} << kMinimalConfiguration;

    auto health_monitor = HealthMonitorBuilder::Load(path);

    ASSERT_TRUE(health_monitor.has_value());
    EXPECT_TRUE(health_monitor.value()->GetHeartbeatMonitor(MonitorTagView{"hb"}).has_value());
}

TEST(HealthMonitorBuilderTest, LoadReadsDefaultFile)
{
    RecordLoadTest("Check that Load() creates the health monitor from ./etc/hmon_config.json.");
    const std::string directory{MakeTemporaryDirectory("with_default_file")};
    ASSERT_EQ(::mkdir((directory + "/etc").c_str(), 0700), 0);
    std::ofstream{directory + "/etc/hmon_config.json", std::ios::trunc} << kMinimalConfiguration;
    const ScopedWorkingDirectory working_directory{directory};

    auto health_monitor = HealthMonitorBuilder::Load();

    ASSERT_TRUE(health_monitor.has_value());
    EXPECT_TRUE(health_monitor.value()->GetHeartbeatMonitor(MonitorTagView{"hb"}).has_value());
}

TEST(HealthMonitorBuilderTest, LoadWithoutDefaultFile)
{
    RecordLoadTest("Check that Load() without ./etc/hmon_config.json gives configuration file not found.");
    const ScopedWorkingDirectory working_directory{MakeTemporaryDirectory("without_default_file")};

    ExpectError(HealthMonitorBuilder::Load(), ErrorCode::kConfigFileNotFound);
}

TEST(HealthMonitorBuilderTest, LoadReportsCreateErrors)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__monitor_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Check that Load() of a file that the schema accepts but that repeats a monitor tag gives an invalid "
        "argument, as Build() does.");
    const std::string path{::testing::TempDir() + "repeated_tag_hmon_config.json"};
    std::ofstream{path, std::ios::trunc}
        << R"({"schema_version":1,"heartbeat_monitors":[)"
           R"({"tag":"hb","range":{"min_ms":100,"max_ms":200}},{"tag":"hb","range":{"min_ms":100,"max_ms":200}}]})";

    ExpectError(HealthMonitorBuilder::Load(path), ErrorCode::kInvalidArgument);
}

TEST(HealthMonitorBuilderTest, LoadRejectsFlatBuffersExtension)
{
    RecordLoadTest("Check that Load(file_name) of a FlatBuffers .bin file gives an invalid configuration.");
    const std::string path{::testing::TempDir() + "extension.bin"};
    std::ofstream{path, std::ios::trunc} << kMinimalConfiguration;

    ExpectError(HealthMonitorBuilder::Load(path), ErrorCode::kInvalidConfiguration);
}

TEST(HealthMonitorBuilderTest, LoadRejectsOtherExtensions)
{
    RecordLoadTest("Check that Load(file_name) of a file not ending in .json gives an invalid configuration.");

    for (const std::string& name : std::initializer_list<std::string>{"extension.txt", "extension.fbs", "extension"})
    {
        SCOPED_TRACE(name);
        const std::string path{::testing::TempDir() + name};
        std::ofstream{path, std::ios::trunc} << kMinimalConfiguration;

        ExpectError(HealthMonitorBuilder::Load(path), ErrorCode::kInvalidConfiguration);
    }
}

TEST(HealthMonitorBuilderTest, LoadChecksExtensionBeforeFile)
{
    RecordLoadTest("Check that Load(file_name) of a missing .txt file gives an invalid configuration.");

    ExpectError(HealthMonitorBuilder::Load(::testing::TempDir() + "absent.txt"), ErrorCode::kInvalidConfiguration);
}
