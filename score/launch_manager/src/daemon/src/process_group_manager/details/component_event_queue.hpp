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

#ifndef SCORE_LCM_COMPONENT_EVENT_QUEUE_HPP_INCLUDED
#define SCORE_LCM_COMPONENT_EVENT_QUEUE_HPP_INCLUDED

#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>

#include "score/mw/launch_manager/common/concurrency/concurrency_error_domain.hpp"
#include "score/mw/launch_manager/common/concurrency/mpsc_bounded_queue.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_event.hpp"
#include "score/mw/launch_manager/process_group_manager/details/icomponent_event_publisher_consumer.hpp"

namespace score::mw::lifecycle::internal
{

/// @brief Queue of ComponentEvents produced by worker/OS-handler threads and consumed
/// exclusively by the main thread, backed by a fixed-capacity MpscBoundedQueue.
class ComponentEventQueue final : public IComponentEventPublisherConsumer
{
  public:
    /// @brief Capacity of a queue for the given number of components.
    /// @details Overflowing the queue is a critical error, so the capacity covers the worst case of events that can
    /// be queued before the main thread drains the queue.
    static constexpr std::size_t capacityFor(std::size_t components) noexcept
    {
        /// @brief Maximum number of control requests (GetActiveRunTarget, SetRequestedRunTarget) queued at the same
        /// time.
        constexpr std::size_t kMaxConcurrentControlRequests = 2U;
        // One result per job (activate, deactivate or recover) for each component
        constexpr std::size_t kJobResultsPerComponent = 1U;
        // UnexpectedTermination events, at most one per component
        constexpr std::size_t kTerminationsPerComponent = 1U;
        // SupervisionFailure events, at most one per component
        constexpr std::size_t kSupervisionFailuresPerComponent = 1U;
        // Generic buffer, one spare slot per component
        constexpr std::size_t kBufferEventsPerComponent = 1U;

        constexpr std::size_t kEventsPerComponent = kJobResultsPerComponent + kTerminationsPerComponent +
                                                    kSupervisionFailuresPerComponent + kBufferEventsPerComponent;

        return (components * kEventsPerComponent) + kMaxConcurrentControlRequests;
    }

    /// @brief Creates a queue that holds the worst case number of events for the given number of components.
    /// @param components Number of components the queue serves.
    explicit ComponentEventQueue(std::size_t components)
        : queue_(capacityFor(components)), capacity_(capacityFor(components))
    {
    }

    /// @brief Stops the queue so that no thread stays blocked in waitForEvents().
    ~ComponentEventQueue()
    {
        stop();
    }

    ComponentEventQueue(const ComponentEventQueue&) = delete;
    ComponentEventQueue& operator=(const ComponentEventQueue&) = delete;
    ComponentEventQueue(ComponentEventQueue&&) = delete;
    ComponentEventQueue& operator=(ComponentEventQueue&&) = delete;

    /// @brief Enqueues an event. If the queue is full, the event is dropped immediately and
    /// getOverflow() will subsequently return true.
    /// @param event Event to transfer to the main thread.
    /// @returns False if the event is dropped.
    [[nodiscard]] bool push(ComponentEvent&& event) override
    {
        auto result = queue_.push(std::move(event));
        if (!result.has_value())
        {
            if (result.error() == mw::lifecycle::internal::ConcurrencyErrc::kOverflow)
            {
                overflow_.store(true, std::memory_order_release);
            }
            return false;
        }
        return true;
    }

    /// @brief Waits up to timeout for at least one event to become available.
    /// @param timeout Maximum time to wait. A `timeout` of zero means "check once, don't
    ///        block", NOT "wait forever" -- see MpscBoundedQueue::wait().
    /// @return true if an event is available (drain via getNextEvent()), false on timeout.
    [[nodiscard]] bool waitForEvents(std::chrono::milliseconds timeout) override
    {
        return queue_.wait(timeout).has_value();
    }

    /// @brief Returns the next available event without blocking, or std::nullopt if none right
    /// now. Call repeatedly until nullopt to drain everything currently queued.
    /// @details A requested shutdown is returned once, before any queued event: as ShutdownRequested or as
    /// FastShutdownRequested, depending on the first request.
    [[nodiscard]] std::optional<ComponentEvent> getNextEvent() override
    {
        if (!shutdown_delivered_)
        {
            const ShutdownKind requested = shutdown_requested_.load(std::memory_order_acquire);
            if (requested != ShutdownKind::kNone)
            {
                shutdown_delivered_ = true;
                if (requested == ShutdownKind::kFast)
                {
                    return ComponentEvent{FastShutdownRequested{}};
                }
                return ComponentEvent{ShutdownRequested{}};
            }
        }
        return queue_.tryPop();
    }

    /// @brief Requests the shutdown, which getNextEvent() returns as ShutdownRequested.
    /// @details The request does not take a slot of the queue, so it is delivered even if the queue is full or has
    /// overflowed. Only the first shutdown request, regular or fast, is delivered.
    /// @returns False if a shutdown was already requested.
    [[nodiscard]] bool requestShutdown()
    {
        return request(ShutdownKind::kRegular);
    }

    /// @brief Requests the fast shutdown, which getNextEvent() returns as FastShutdownRequested.
    /// @details Like requestShutdown(), it does not take a slot of the queue and only the first shutdown request is
    /// delivered.
    /// @returns False if a shutdown, regular or fast, was already requested.
    [[nodiscard]] bool requestFastShutdown()
    {
        return request(ShutdownKind::kFast);
    }

    /// @return True if the first shutdown request was a fast shutdown.
    [[nodiscard]] bool isFastShutdownRequested() const
    {
        return shutdown_requested_.load(std::memory_order_acquire) == ShutdownKind::kFast;
    }

    /// @return True if an event was ever dropped due to the queue being full.
    [[nodiscard]] bool getOverflow() const override
    {
        return overflow_.load(std::memory_order_acquire);
    }

    /// @brief Permanently marks the queue stopped and wakes any thread currently blocked in
    /// waitForEvents().
    void stop() override
    {
        queue_.stop();
    }

    /// @brief Get the max number of items that can be stored in this queue
    [[nodiscard]] std::size_t capacity() override
    {
        return capacity_;
    }

  private:
    /// @brief The kind of the first shutdown request.
    enum class ShutdownKind : std::uint8_t
    {
        kNone,
        kRegular,
        kFast,
    };

    /// @brief Records the first shutdown request and wakes the consumer.
    /// @returns False if a shutdown was already requested.
    [[nodiscard]] bool request(const ShutdownKind kind)
    {
        ShutdownKind expected{ShutdownKind::kNone};
        if (!shutdown_requested_.compare_exchange_strong(expected, kind, std::memory_order_acq_rel))
        {
            return false;
        }
        queue_.wake();
        return true;
    }

    /// @brief Bounded queue transferring events from producer threads to the main thread.
    mw::lifecycle::internal::MpscBoundedQueue<ComponentEvent> queue_;
    /// @brief Maximum number of events that can be queued.
    std::size_t capacity_;
    /// @brief Sticky flag indicating that an event was dropped because the queue was full.
    std::atomic<bool> overflow_{false};
    /// @brief Set by the first requestShutdown() or requestFastShutdown(). Every shutdown trigger sets it.
    std::atomic<ShutdownKind> shutdown_requested_{ShutdownKind::kNone};
    /// @brief True once getNextEvent() returned the requested shutdown. Only accessed by the consumer thread.
    bool shutdown_delivered_{false};
};

}  // namespace score::mw::lifecycle::internal

#endif  // SCORE_LCM_COMPONENT_EVENT_QUEUE_HPP_INCLUDED
