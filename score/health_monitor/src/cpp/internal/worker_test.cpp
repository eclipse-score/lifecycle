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

#include "score/health_monitor/src/cpp/internal/worker.h"

#include "score/health_monitor/src/cpp/internal/fake_monotonic_time.h"
#include "score/health_monitor/src/cpp/internal/monitor_evaluator.h"
#include "score/health_monitor/src/cpp/internal/test_helpers.h"
#include "score/health_monitor/supervisor_client.h"
#include "score/health_monitor/thread_parameters.h"
#include "score/mw/log/recorder_mock.h"
#include "score/os/mocklib/time_mock.h"
#include "score/os/time.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <score/utility.hpp>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <climits>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <memory>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if defined(__QNX__)
#include <sys/neutrino.h>
#else
#include <pthread.h>
#include <sched.h>
#endif

using namespace score::health_monitor;
using namespace score::health_monitor::details;
using namespace std::chrono_literals;

namespace
{

/// @brief Counts evaluations and runs on the worker thread.
class FakeEvaluator final : public MonitorEvaluator
{
  public:
    bool Evaluate(const std::chrono::steady_clock::time_point) noexcept override
    {
        const int call{calls.fetch_add(1) + 1};
        const bool passed{call < fail_from_call.load()};
        std::this_thread::sleep_for(delay);
        if (inspect)
        {
            inspect();
        }
        return passed;
    }

    std::atomic<int> calls{0};
    std::atomic<int> fail_from_call{1 << 30};
    std::chrono::milliseconds delay{0};
    void (*inspect)(){nullptr};
};

class FakeClient final : public SupervisorClient
{
  public:
    score::Result<void> Connect() noexcept override
    {
        return {};
    }

    void NotifyAlive() noexcept override
    {
        notifications.fetch_add(1);
    }

    std::atomic<int> notifications{0};
};

class WorkerTest : public ::testing::Test
{
  protected:
    std::unique_ptr<Worker> Start(
        const std::chrono::milliseconds supervisor_cycle,
        const std::chrono::milliseconds internal_cycle,
        const score::os::Time& time = score::os::Time::instance())
    {
        pointers_ = {&evaluator_};
        return std::make_unique<Worker>(
            score::cpp::span<MonitorEvaluator* const>{pointers_},
            supervisor_cycle,
            client_,
            internal_cycle,
            parameters_,
            time);
    }

    FakeEvaluator evaluator_;
    FakeClient client_;
    std::vector<MonitorEvaluator*> pointers_;
    // Outlives the worker, which keeps a reference.
    ThreadParameters parameters_{};
};

// gtest runs "DeathTest" suites first, so the test forks before other tests start threads.
using WorkerDeathTest = WorkerTest;

}  // namespace

TEST_F(WorkerTest, HealthyEvaluatorKeepsNotifyingAlive)
{
    RecordProperty(
        "PartiallyVerifies", "comp_req__health_monitor__alive_notify, comp_req__health_monitor__cyclic_eval");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description",
        "Check that a worker with a healthy monitor evaluates it every cycle and keeps notifying alive.");

    const auto worker = Start(5ms, 5ms);

    EXPECT_TRUE(WaitFor([&] {
        return evaluator_.calls.load() >= 5;
    }));
    EXPECT_TRUE(WaitFor([&] {
        return client_.notifications.load() >= 3;
    }));
}

TEST_F(WorkerTest, HealthyCyclesDoNotLogOnTheWorkerThread)
{
    RecordProperty(
        "PartiallyVerifies", "comp_req__health_monitor__detect_latency, comp_req__health_monitor__alive_notify");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "Check that a worker whose monitors pass logs nothing on its thread, so a blocked log backend cannot "
        "delay an evaluation or an alive notification.");

    const std::thread::id test_thread{std::this_thread::get_id()};
    std::atomic<int> worker_records{0};
    ::testing::NiceMock<score::mw::log::RecorderMock> recorder;
    ON_CALL(recorder, StartRecord(::testing::_, ::testing::_))
        .WillByDefault([test_thread, &worker_records](const std::string_view, const score::mw::log::LogLevel) {
            if (std::this_thread::get_id() != test_thread)
            {
                worker_records.fetch_add(1);
            }

            return score::cpp::optional<score::mw::log::SlotHandle>{};
        });
    // Installed before the worker starts and removed after it is joined, so the worker never sees the switch.
    const ScopedLogRecorder scoped_recorder{recorder};
    auto worker = Start(5ms, 5ms);

    ASSERT_TRUE(WaitFor([&] {
        return evaluator_.calls.load() >= 5;
    }));
    ASSERT_TRUE(WaitFor([&] {
        return client_.notifications.load() >= 3;
    }));
    const int records_while_healthy{worker_records.load()};
    worker.reset();

    EXPECT_EQ(records_while_healthy, 0);
}

TEST_F(WorkerTest, FailingEvaluatorStopsNotificationsAndEvaluations)
{
    RecordProperty(
        "PartiallyVerifies", "comp_req__health_monitor__failure_latch, comp_req__health_monitor__alive_withhold");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description",
        "Check that after the first failure the worker neither notifies alive nor evaluates the monitors again.");

    evaluator_.fail_from_call = 1;
    const auto worker = Start(1ms, 5ms);

    ASSERT_TRUE(WaitFor([&] {
        return evaluator_.calls.load() >= 1;
    }));
    // A negative property needs an observation window: well over ten cycles.
    std::this_thread::sleep_for(100ms);
    EXPECT_EQ(evaluator_.calls.load(), 1);
    EXPECT_EQ(client_.notifications.load(), 0);
}

TEST_F(WorkerTest, FailureAfterHealthyCyclesLatches)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__failure_latch");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description", "Check that a failure after healthy cycles stops further evaluations and notifications.");

    evaluator_.fail_from_call = 4;
    const auto worker = Start(1ms, 5ms);

    ASSERT_TRUE(WaitFor([&] {
        return evaluator_.calls.load() >= 4;
    }));
    // Settle: the failing run ends before the notification count can change again.
    std::this_thread::sleep_for(100ms);
    const int notifications{client_.notifications.load()};
    std::this_thread::sleep_for(100ms);
    EXPECT_EQ(evaluator_.calls.load(), 4);
    EXPECT_EQ(client_.notifications.load(), notifications);
}

TEST_F(WorkerDeathTest, FailedClockReadOnTheWorkerThreadAborts)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__fail_silent");
    RecordProperty("TestType", "fault-injection");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "Check that a clock read that fails on the worker thread after a healthy cycle aborts the process.");

    // Only the worker evaluates, so the first failed read comes after the second evaluation on its thread.
    ::testing::StrictMock<score::os::TimeMock> time;
    EXPECT_CALL(time, clock_gettime(CLOCK_MONOTONIC, ::testing::_))
        .WillRepeatedly(
            [this](const clockid_t, timespec* const tp) -> score::cpp::expected<std::int32_t, score::os::Error> {
                if (evaluator_.calls.load() >= 2)
                {
                    std::fputs("injected clock failure", stderr);
                    return score::cpp::make_unexpected(score::os::Error::createFromErrno(EINVAL));
                }
                *tp = ToTimespec(std::chrono::steady_clock::now());
                return 0;
            });

    // The wait ends only if the process survives, and then the test fails.
    EXPECT_EXIT(
        {
            const auto worker = Start(5ms, 5ms, time);
            score::cpp::ignore = WaitFor([] {
                return false;
            });
        },
        ::testing::KilledBySignal(SIGABRT),
        "injected clock failure");
}

TEST_F(WorkerTest, EvaluatorSlowerThanTheCycleKeepsTheWorkerRunning)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "Check that an evaluation that overruns the internal cycle neither stops the worker nor corrupts the timing.");

    evaluator_.delay = 25ms;
    const auto worker = Start(5ms, 5ms);

    EXPECT_TRUE(WaitFor([&] {
        return evaluator_.calls.load() >= 4;
    }));
    EXPECT_TRUE(WaitFor([&] {
        return client_.notifications.load() >= 1;
    }));
}

TEST_F(WorkerTest, DestructionDoesNotWaitOutTheCycle)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description", "Check that destroying a worker with a ten second cycle returns in well under one second.");

    auto worker = Start(10s, 10s);

    const auto begin = std::chrono::steady_clock::now();
    worker.reset();
    const auto elapsed = std::chrono::steady_clock::now() - begin;

    EXPECT_LT(elapsed, 1s);
    EXPECT_EQ(evaluator_.calls.load(), 0);
}

TEST_F(WorkerTest, CycleAtTheClockLimitWaitsForTheStopRequest)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Check that a worker whose cycle end lies beyond the steady clock range does not evaluate and "
        "still stops at once on destruction.");

    const std::chrono::milliseconds clock_limit{
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::duration::max())};
    auto worker = Start(clock_limit, clock_limit);

    std::this_thread::sleep_for(100ms);
    EXPECT_EQ(evaluator_.calls.load(), 0);
    EXPECT_EQ(client_.notifications.load(), 0);

    const auto begin = std::chrono::steady_clock::now();
    worker.reset();
    EXPECT_LT(std::chrono::steady_clock::now() - begin, 1s);
}

namespace
{

using TimePoint = std::chrono::steady_clock::time_point;

constexpr std::chrono::milliseconds kGridCycle{std::chrono::hours{1}};
constexpr std::chrono::milliseconds kQuietSupervisorCycle{std::chrono::hours{1000}};

/// @brief Sets the fake clock at the end of each evaluation.
class ClockEvaluator final : public MonitorEvaluator
{
  public:
    ClockEvaluator(TimePoint& clock, std::vector<TimePoint> clock_after)
        : clock_{clock}, clock_after_{std::move(clock_after)}
    {
    }

    bool Evaluate(const TimePoint) noexcept override
    {
        const std::size_t call{calls.fetch_add(1U)};
        if (call < clock_after_.size())
        {
            clock_ = clock_after_[call];
        }

        return true;
    }

    std::atomic<std::size_t> calls{0U};

  private:
    TimePoint& clock_;
    std::vector<TimePoint> clock_after_;
};

/// @brief Runs a worker on a fake clock and counts its cycles until its wait blocks.
/// @note The worker reads the fake clock but waits on the real clock.
/// A wait for a cycle end earlier than the real time returns at once, so those cycles run back to back.
/// The first cycle end later than the real time blocks the worker until its destruction.
class WorkerCycleGridTest : public ::testing::Test
{
  protected:
    /// @brief Returns the start that puts the real time 30 minutes after the end of cycle `cycle`.
    static TimePoint StartWithTheRealTimeAfterCycle(const int cycle)
    {
        return std::chrono::steady_clock::now() - (cycle * kGridCycle) - std::chrono::minutes{30};
    }

    static TimePoint GridEnd(const TimePoint start, const int cycle)
    {
        return start + (cycle * kGridCycle);
    }

    /// @param start Fake time at the start of the worker. The worker also reads it as the wake of cycle 1.
    /// @param clock_after Fake time that evaluation k sets. The worker reads it as the wake of cycle k + 1.
    std::size_t EvaluationsUntilTheWaitBlocks(
        const TimePoint start,
        const std::chrono::milliseconds cycle,
        std::vector<TimePoint> clock_after)
    {
        clock_ = start;
        ReportMonotonicTime(time_, clock_);
        ClockEvaluator evaluator{clock_, std::move(clock_after)};
        const std::vector<MonitorEvaluator*> pointers{&evaluator};
        const Worker worker{
            score::cpp::span<MonitorEvaluator* const>{pointers},
            kQuietSupervisorCycle,
            client_,
            cycle,
            parameters_,
            time_};

        EXPECT_TRUE(WaitFor([&evaluator] {
            return evaluator.calls.load() > 0U;
        }));
        // The deadline ends a run whose cycles never block.
        const auto deadline = std::chrono::steady_clock::now() + kWaitTimeout;
        std::size_t previous{0U};
        std::size_t count{evaluator.calls.load()};
        while ((count != previous) && (std::chrono::steady_clock::now() < deadline))
        {
            previous = count;
            std::this_thread::sleep_for(100ms);
            count = evaluator.calls.load();
        }

        return count;
    }

    ::testing::StrictMock<score::os::TimeMock> time_;
    TimePoint clock_{};
    FakeClient client_;
    ThreadParameters parameters_{};
};

}  // namespace

TEST_F(WorkerCycleGridTest, WakeLessThanOneCycleLateKeepsTheGrid)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty(
        "Description", "Check that a wake 1 ns less than one cycle late keeps the next cycle end on the grid.");

    const TimePoint start{StartWithTheRealTimeAfterCycle(3)};

    EXPECT_EQ(EvaluationsUntilTheWaitBlocks(start, kGridCycle, {GridEnd(start, 3) - 1ns, GridEnd(start, 3)}), 3U);
}

TEST_F(WorkerCycleGridTest, WakeOneCycleLateStartsANewGrid)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty(
        "Description", "Check that a wake exactly one cycle late starts a new grid one cycle after the wake.");

    const TimePoint start{StartWithTheRealTimeAfterCycle(3)};

    EXPECT_EQ(EvaluationsUntilTheWaitBlocks(start, kGridCycle, {GridEnd(start, 3)}), 2U);
}

TEST_F(WorkerCycleGridTest, WakeSeveralCyclesLateRunsNoCatchUpCycles)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Check that the worker runs no cycle for the grid ends that a wake more than three cycles late passed.");

    const TimePoint start{StartWithTheRealTimeAfterCycle(5)};

    EXPECT_EQ(EvaluationsUntilTheWaitBlocks(start, kGridCycle, {GridEnd(start, 5) + 2min}), 2U);
}

TEST_F(WorkerCycleGridTest, CycleAfterAnOverrunStartsAtOnce)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty("Description", "Check that the cycle after an evaluation of one and a half cycles starts at once.");

    const TimePoint start{StartWithTheRealTimeAfterCycle(2)};

    EXPECT_EQ(EvaluationsUntilTheWaitBlocks(start, kGridCycle, {GridEnd(start, 2) + 30min}), 2U);
}

TEST_F(WorkerCycleGridTest, LateWakeNearTheClockLimitWaitsForTheStopRequest)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty(
        "Description",
        "Check that the worker waits for the stop request when a late wake puts the next cycle end past the "
        "steady clock range.");

    const TimePoint start{std::chrono::steady_clock::now() - 10ms};

    EXPECT_EQ(EvaluationsUntilTheWaitBlocks(start, 1ms, {TimePoint::max() - 500us}), 2U);
}

namespace
{

/// @brief CPU indices the calling thread may run on.
std::vector<std::size_t> AllowedCpus()
{
    std::vector<std::size_t> cpus;
#if defined(__QNX__)
    unsigned runmask{0U};
    if (::ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET, &runmask) != -1)
    {
        for (std::size_t cpu{0U}; cpu < sizeof(runmask) * CHAR_BIT; ++cpu)
        {
            if ((runmask & (1U << cpu)) != 0U)
            {
                cpus.push_back(cpu);
            }
        }
    }
#else
    cpu_set_t set;
    CPU_ZERO(&set);
    if (::pthread_getaffinity_np(::pthread_self(), sizeof(set), &set) == 0)
    {
        for (std::size_t cpu{0U}; cpu < CPU_SETSIZE; ++cpu)
        {
            if (CPU_ISSET(cpu, &set) != 0)
            {
                cpus.push_back(cpu);
            }
        }
    }
#endif
    return cpus;
}

std::atomic<std::size_t> g_observed_cpu_count{0U};
std::atomic<std::size_t> g_observed_first_cpu{0U};

void RecordAffinity()
{
    const std::vector<std::size_t> cpus{AllowedCpus()};
    g_observed_first_cpu = cpus.empty() ? 0U : cpus.front();
    g_observed_cpu_count = cpus.size();
}

}  // namespace

TEST_F(WorkerTest, AppliesTheAffinityToTheWorkerThread)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Check that the worker thread runs only on the CPU that the affinity names, the highest one the "
        "test thread may use.");

    const std::vector<std::size_t> allowed{AllowedCpus()};
    ASSERT_FALSE(allowed.empty());
    const std::size_t cpu{allowed.back()};

    g_observed_cpu_count = 0U;
    g_observed_first_cpu = 0U;
    evaluator_.inspect = &RecordAffinity;
    const std::vector<std::size_t> cpus{cpu};
    parameters_ = ThreadParameters{}.WithAffinity(cpus);
    const auto worker = Start(5ms, 5ms);

    ASSERT_TRUE(WaitFor([&] {
        return g_observed_cpu_count.load() != 0U;
    }));
    EXPECT_EQ(g_observed_cpu_count.load(), 1U);
    EXPECT_EQ(g_observed_first_cpu.load(), cpu);
}
