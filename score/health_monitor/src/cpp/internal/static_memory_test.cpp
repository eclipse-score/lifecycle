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

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <new>
#include <string_view>
#include <thread>
#include <utility>

// This binary replaces the global allocation functions, so it counts every `operator new` of every thread.
// It is separate from :tests, because the replacement applies to the whole program.

namespace
{

std::atomic<bool> g_counting{false};
std::atomic<std::size_t> g_allocations{0U};

void* CountedAllocate(const std::size_t size) noexcept
{
    if (g_counting.load(std::memory_order_relaxed))
    {
        g_allocations.fetch_add(1U, std::memory_order_relaxed);
    }
    return std::malloc((size == 0U) ? 1U : size);
}

void* CountedAllocateAligned(const std::size_t size, const std::align_val_t alignment) noexcept
{
    if (g_counting.load(std::memory_order_relaxed))
    {
        g_allocations.fetch_add(1U, std::memory_order_relaxed);
    }
    const auto align = static_cast<std::size_t>(alignment);
    const std::size_t rounded{((size + align - 1U) / align) * align};
    return std::aligned_alloc(align, (rounded == 0U) ? align : rounded);
}

void* AllocateOrAbort(void* const memory) noexcept
{
    if (memory == nullptr)
    {
        std::abort();
    }
    return memory;
}

}  // namespace

void* operator new(const std::size_t size)
{
    return AllocateOrAbort(CountedAllocate(size));
}

void* operator new[](const std::size_t size)
{
    return AllocateOrAbort(CountedAllocate(size));
}

void* operator new(const std::size_t size, const std::nothrow_t&) noexcept
{
    return CountedAllocate(size);
}

void* operator new[](const std::size_t size, const std::nothrow_t&) noexcept
{
    return CountedAllocate(size);
}

void* operator new(const std::size_t size, const std::align_val_t alignment)
{
    return AllocateOrAbort(CountedAllocateAligned(size, alignment));
}

void* operator new[](const std::size_t size, const std::align_val_t alignment)
{
    return AllocateOrAbort(CountedAllocateAligned(size, alignment));
}

void* operator new(const std::size_t size, const std::align_val_t alignment, const std::nothrow_t&) noexcept
{
    return CountedAllocateAligned(size, alignment);
}

void* operator new[](const std::size_t size, const std::align_val_t alignment, const std::nothrow_t&) noexcept
{
    return CountedAllocateAligned(size, alignment);
}

void operator delete(void* const memory) noexcept
{
    std::free(memory);
}

void operator delete[](void* const memory) noexcept
{
    std::free(memory);
}

void operator delete(void* const memory, std::size_t) noexcept
{
    std::free(memory);
}

void operator delete[](void* const memory, std::size_t) noexcept
{
    std::free(memory);
}

void operator delete(void* const memory, const std::nothrow_t&) noexcept
{
    std::free(memory);
}

void operator delete[](void* const memory, const std::nothrow_t&) noexcept
{
    std::free(memory);
}

void operator delete(void* const memory, std::align_val_t) noexcept
{
    std::free(memory);
}

void operator delete[](void* const memory, std::align_val_t) noexcept
{
    std::free(memory);
}

void operator delete(void* const memory, std::size_t, std::align_val_t) noexcept
{
    std::free(memory);
}

void operator delete[](void* const memory, std::size_t, std::align_val_t) noexcept
{
    std::free(memory);
}

void operator delete(void* const memory, std::align_val_t, const std::nothrow_t&) noexcept
{
    std::free(memory);
}

void operator delete[](void* const memory, std::align_val_t, const std::nothrow_t&) noexcept
{
    std::free(memory);
}

namespace score::health_monitor::details
{
namespace
{

using namespace std::chrono_literals;

// Every tag is longer than the small-string buffer, so a copy of a tag after Start would allocate.
const MonitorTag kDeadlineMonitor{"deadline monitor with a long tag"};
const MonitorTag kHeartbeatMonitor{"heartbeat monitor with a long tag"};
const MonitorTag kLogicMonitor{"logic monitor with a long tag"};
const DeadlineTag kDeadline{"deadline with a long tag"};
const StateTag kStateA{"first state with a long tag"};
const StateTag kStateB{"second state with a long tag"};

/// @brief Supervisor client that counts alive notifications and allocates nothing, unlike a gmock mock.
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

/// @brief Log recorder that counts the warnings of every thread except its creator and allocates nothing.
/// It returns no slot, so `mw::log` discards the content of each record.
class WorkerWarningCounter final : public score::mw::log::RecorderMock
{
  public:
    score::cpp::optional<score::mw::log::SlotHandle> StartRecord(
        const std::string_view,
        const score::mw::log::LogLevel log_level) noexcept override
    {
        if ((log_level == score::mw::log::LogLevel::kWarn) && (std::this_thread::get_id() != creator_))
        {
            warnings_.fetch_add(1U);
        }
        return {};
    }

    std::size_t Warnings() const noexcept
    {
        return warnings_.load();
    }

  private:
    const std::thread::id creator_{std::this_thread::get_id()};
    std::atomic<std::size_t> warnings_{0U};
};

/// @brief Stops counting allocations when destroyed, so a failed assertion does not leave counting on.
class ScopedAllocationCount final
{
  public:
    ScopedAllocationCount() noexcept
    {
        g_allocations.store(0U);
        g_counting.store(true);
    }

    ScopedAllocationCount(const ScopedAllocationCount&) = delete;
    ScopedAllocationCount(ScopedAllocationCount&&) = delete;
    ScopedAllocationCount& operator=(const ScopedAllocationCount&) = delete;
    ScopedAllocationCount& operator=(ScopedAllocationCount&&) = delete;

    ~ScopedAllocationCount() noexcept
    {
        g_counting.store(false);
    }

    std::size_t Stop() noexcept
    {
        g_counting.store(false);
        return g_allocations.load();
    }
};

class StaticMemoryTest : public ::testing::Test
{
  protected:
    /// @brief Returns a configuration without monitors and with 5 ms cycles.
    static HealthMonitorConfig Config()
    {
        HealthMonitorConfig config;
        config.internal_processing_cycle = 5ms;
        config.supervisor_api_cycle = 5ms;
        return config;
    }

    void Create(HealthMonitorConfig config)
    {
        auto created = HealthMonitorImpl::Create(
            std::move(config), std::make_unique<CountingSupervisorClient>(notifications_), score::os::Time::instance());
        ASSERT_TRUE(created.has_value());
        health_monitor_ = std::move(created).value();
    }

    /// @brief Starts the health monitor and expects no allocation until the alive notification after the last report.
    /// @param report Called with the round number every 5 ms for 300 ms.
    template <typename Report>
    void ExpectNoAllocationAfterStart(Report report)
    {
        ASSERT_TRUE(health_monitor_->Start().has_value());

        std::size_t allocations{0U};
        std::size_t notifications_before_last_round{0U};
        {
            ScopedAllocationCount count;
            const auto end = std::chrono::steady_clock::now() + 300ms;
            for (std::size_t round{0U}; std::chrono::steady_clock::now() < end; ++round)
            {
                report(round);
                std::this_thread::sleep_for(5ms);
            }
            notifications_before_last_round = notifications_.load();
            // The worker still notifies alive, so every monitor passed its evaluations.
            EXPECT_TRUE(WaitFor([this, notifications_before_last_round] {
                return notifications_.load() > notifications_before_last_round;
            }));
            allocations = count.Stop();
        }

        EXPECT_GT(notifications_before_last_round, 10U);
        EXPECT_EQ(allocations, 0U);
    }

    // The supervisor client refers to the count, so the count outlives the health monitor.
    std::atomic<std::size_t> notifications_{0U};
    std::unique_ptr<HealthMonitorImpl> health_monitor_;
};

TEST_F(StaticMemoryTest, HeartbeatDoesNotAllocate)
{
    RecordProperty(
        "PartiallyVerifies", "comp_req__health_monitor__static_memory, comp_req__health_monitor__nonblocking_api");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description",
        "Check that no thread allocates through operator new after Start returns, while the application reports "
        "heartbeats and the worker evaluates and notifies alive.");

    auto config = Config();
    config.heartbeat_monitors.push_back(
        HeartbeatMonitorConfig{MonitorTag{kHeartbeatMonitor.View()}, MakeRange(10ms, 5000ms)});
    Create(std::move(config));
    auto heartbeat_monitor = health_monitor_->GetHeartbeatMonitor(kHeartbeatMonitor);
    ASSERT_TRUE(heartbeat_monitor.has_value());

    ExpectNoAllocationAfterStart([&heartbeat_monitor](const std::size_t round) {
        // The application sends a heartbeat every 50 ms, which is above the 10 ms minimum.
        // No internal processing cycle sees two heartbeats.
        if ((round % 10U) == 5U)
        {
            heartbeat_monitor.value()->Heartbeat();
        }
    });
}

TEST_F(StaticMemoryTest, DeadlineStartAndStopDoNotAllocate)
{
    RecordProperty(
        "PartiallyVerifies", "comp_req__health_monitor__static_memory, comp_req__health_monitor__nonblocking_api");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description",
        "Check that no thread allocates through operator new after Start returns, while the application starts and "
        "stops a deadline and the worker evaluates and notifies alive.");

    auto config = Config();
    config.deadline_monitors.push_back(DeadlineMonitorConfig{MonitorTag{kDeadlineMonitor.View()}, {}});
    config.deadline_monitors.back().deadlines.push_back(
        DeadlineConfig{DeadlineTag{kDeadline.View()}, MakeRange(0ms, 5000ms)});
    Create(std::move(config));
    auto deadline_monitor = health_monitor_->GetDeadlineMonitor(kDeadlineMonitor);
    ASSERT_TRUE(deadline_monitor.has_value());
    auto deadline = deadline_monitor.value()->GetDeadline(kDeadline);
    ASSERT_TRUE(deadline.has_value());

    ExpectNoAllocationAfterStart([&deadline](const std::size_t) {
        // The handle stops the deadline when it is destroyed.
        const auto handle = deadline.value()->Start();
        EXPECT_TRUE(handle.has_value());
    });
}

TEST_F(StaticMemoryTest, LogicTransitionAndStateDoNotAllocate)
{
    RecordProperty(
        "PartiallyVerifies", "comp_req__health_monitor__static_memory, comp_req__health_monitor__nonblocking_api");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description",
        "Check that no thread allocates through operator new after Start returns, while the application makes state "
        "transitions with tags longer than the small-string buffer and reads the current state, and the worker "
        "evaluates and notifies alive.");

    auto config = Config();
    config.logic_monitors.push_back(TwoStateLogicConfig(kLogicMonitor, kStateA, kStateB));
    Create(std::move(config));
    auto logic_monitor = health_monitor_->GetLogicMonitor(kLogicMonitor);
    ASSERT_TRUE(logic_monitor.has_value());

    ExpectNoAllocationAfterStart([&logic_monitor](const std::size_t round) {
        const StateTag& target = ((round % 2U) == 0U) ? kStateB : kStateA;
        EXPECT_TRUE(logic_monitor.value()->Transition(target).has_value());
        const auto state = logic_monitor.value()->State();
        EXPECT_TRUE(state.has_value() && (state.value() == target));
    });
}

TEST_F(StaticMemoryTest, WorkerEvaluationDoesNotAllocate)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__static_memory");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description",
        "Check that no thread allocates through operator new after Start returns, while the worker evaluates a monitor "
        "of every kind and notifies alive.");

    // The heartbeat range ends after the test, so the heartbeat monitor passes without heartbeats.
    auto config = Config();
    config.deadline_monitors.push_back(DeadlineMonitorConfig{MonitorTag{kDeadlineMonitor.View()}, {}});
    config.deadline_monitors.back().deadlines.push_back(
        DeadlineConfig{DeadlineTag{kDeadline.View()}, MakeRange(0ms, 5000ms)});
    config.heartbeat_monitors.push_back(
        HeartbeatMonitorConfig{MonitorTag{kHeartbeatMonitor.View()}, MakeRange(10ms, 5000ms)});
    config.logic_monitors.push_back(TwoStateLogicConfig(kLogicMonitor, kStateA, kStateB));
    Create(std::move(config));
    auto deadline_monitor = health_monitor_->GetDeadlineMonitor(kDeadlineMonitor);
    auto heartbeat_monitor = health_monitor_->GetHeartbeatMonitor(kHeartbeatMonitor);
    auto logic_monitor = health_monitor_->GetLogicMonitor(kLogicMonitor);
    ASSERT_TRUE(deadline_monitor.has_value());
    ASSERT_TRUE(heartbeat_monitor.has_value());
    ASSERT_TRUE(logic_monitor.has_value());

    ExpectNoAllocationAfterStart([](const std::size_t) {
    });
}

TEST_F(StaticMemoryTest, FailedEvaluationDoesNotAllocate)
{
    RecordProperty(
        "PartiallyVerifies", "comp_req__health_monitor__static_memory, comp_req__health_monitor__nonblocking_api");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "requirements-analysis");
    RecordProperty(
        "Description",
        "Check that no thread allocates through operator new after Start returns, while the application makes a failed "
        "report to a monitor of every kind and the worker reports each failure to the log recorder and stops.");

    // The ranges start after the test, so a stop and a heartbeat are too early.
    const TimeRange range{MakeRange(60s, 120s)};
    auto config = Config();
    config.internal_processing_cycle = 200ms;
    config.supervisor_api_cycle = 200ms;
    config.deadline_monitors.push_back(DeadlineMonitorConfig{MonitorTag{kDeadlineMonitor.View()}, {}});
    config.deadline_monitors.back().deadlines.push_back(DeadlineConfig{DeadlineTag{kDeadline.View()}, range});
    config.heartbeat_monitors.push_back(HeartbeatMonitorConfig{MonitorTag{kHeartbeatMonitor.View()}, range});
    config.logic_monitors.push_back(TwoStateLogicConfig(kLogicMonitor, kStateA, kStateB));
    Create(std::move(config));
    auto deadline_monitor = health_monitor_->GetDeadlineMonitor(kDeadlineMonitor);
    auto heartbeat_monitor = health_monitor_->GetHeartbeatMonitor(kHeartbeatMonitor);
    auto logic_monitor = health_monitor_->GetLogicMonitor(kLogicMonitor);
    ASSERT_TRUE(deadline_monitor.has_value());
    ASSERT_TRUE(heartbeat_monitor.has_value());
    ASSERT_TRUE(logic_monitor.has_value());
    auto deadline = deadline_monitor.value()->GetDeadline(kDeadline);
    ASSERT_TRUE(deadline.has_value());
    WorkerWarningCounter recorder;
    const ScopedLogRecorder scoped_recorder{recorder};
    ASSERT_TRUE(health_monitor_->Start().has_value());

    // One warning per monitor kind and the warning that the cycle failed.
    constexpr std::size_t kExpectedWarnings{4U};
    std::size_t allocations{0U};
    {
        ScopedAllocationCount count;
        // A full cycle follows the notification, so one evaluation sees all three reports.
        EXPECT_TRUE(WaitFor([this] {
            return notifications_.load() > 0U;
        }));
        {
            auto handle = deadline.value()->Start();
            EXPECT_TRUE(handle.has_value());
        }
        heartbeat_monitor.value()->Heartbeat();
        EXPECT_FALSE(logic_monitor.value()->Transition(kStateA).has_value());
        EXPECT_TRUE(WaitFor([&recorder] {
            return recorder.Warnings() >= kExpectedWarnings;
        }));
        // The destructor joins the worker, so the count covers the worker until its end.
        health_monitor_.reset();
        allocations = count.Stop();
    }

    EXPECT_EQ(recorder.Warnings(), kExpectedWarnings);
    EXPECT_EQ(allocations, 0U);
}

}  // namespace
}  // namespace score::health_monitor::details
