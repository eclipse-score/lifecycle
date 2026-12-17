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

#include "score/mw/launch_manager/process_group_manager/details/component_event_queue.hpp"

#include <gtest/gtest.h>
#include <chrono>
#include <thread>
#include <variant>

namespace score::mw::lifecycle::internal
{

class ComponentEventQueueTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "interface-test");
        RecordProperty("DerivationTechnique", "explorative-testing");
    }

    ComponentEventQueue queue_{10};
};

TEST_F(ComponentEventQueueTest, WaitForEventsReturnsFalseOnEmptyQueue)
{
    RecordProperty("Description", "Verify waitForEvents returns false promptly when no event has been pushed.");
    EXPECT_FALSE(queue_.waitForEvents(std::chrono::milliseconds{0}));
}

TEST_F(ComponentEventQueueTest, WaitForEventsReturnsTrueAfterPush)
{
    RecordProperty("Description", "Verify waitForEvents returns true once an event has been pushed.");
    EXPECT_TRUE(queue_.push(ActivationSuccessful{IdentifierHash{"process"}}));
    EXPECT_TRUE(queue_.waitForEvents(std::chrono::milliseconds{0}));
}

TEST_F(ComponentEventQueueTest, GetNextEventReturnsNulloptWhenEmpty)
{
    RecordProperty("Description", "Verify getNextEvent returns nullopt when nothing is queued.");
    EXPECT_FALSE(queue_.getNextEvent().has_value());
}

TEST_F(ComponentEventQueueTest, GetNextEventReturnsPushedEventWithPayloadIntact)
{
    RecordProperty("Description", "Verify a pushed event is returned by getNextEvent with its payload preserved.");
    const IdentifierHash process_identifier{"payload"};
    EXPECT_TRUE(queue_.push(ActivationFailed{process_identifier, IComponent::RequestResult::kFailure}));

    auto event = queue_.getNextEvent();
    ASSERT_TRUE(event.has_value());
    ASSERT_TRUE(std::holds_alternative<ActivationFailed>(*event));
    const auto& failed = std::get<ActivationFailed>(*event);
    EXPECT_EQ(failed.node_identifier, process_identifier);
    EXPECT_EQ(failed.reason, IComponent::RequestResult::kFailure);
}

TEST_F(ComponentEventQueueTest, GetNextEventReturnsSupervisionFailureWithPayloadIntact)
{
    RecordProperty(
        "Description",
        "Verify a pushed SupervisionFailure event is returned by getNextEvent with process identifier "
        "and failure timestamp payload preserved.");
    const IdentifierHash process_identifier{"proc_for_supervision_failure"};
    const std::chrono::nanoseconds failure_timestamp{123456};
    EXPECT_TRUE(queue_.push(SupervisionFailure{process_identifier, failure_timestamp}));

    auto event = queue_.getNextEvent();
    ASSERT_TRUE(event.has_value());
    ASSERT_TRUE(std::holds_alternative<SupervisionFailure>(*event));
    const auto& failure = std::get<SupervisionFailure>(*event);
    EXPECT_EQ(failure.process_identifier, process_identifier);
    EXPECT_EQ(failure.failure_timestamp, failure_timestamp);
}

TEST_F(ComponentEventQueueTest, GetNextEventReturnsGetActiveRunTargetWithCompletionSlot)
{
    RecordProperty(
        "Description", "Verify a pushed GetActiveRunTarget event is returned with its CompletionSlot pointer intact.");
    CompletionSlot<Result<IdentifierHash>> slot;
    EXPECT_TRUE(queue_.push(GetActiveRunTarget{&slot}));

    auto event = queue_.getNextEvent();
    ASSERT_TRUE(event.has_value());
    ASSERT_TRUE(std::holds_alternative<GetActiveRunTarget>(*event));
    const auto& get_active = std::get<GetActiveRunTarget>(*event);
    EXPECT_EQ(get_active.completion, &slot);
}

TEST_F(ComponentEventQueueTest, GetNextEventReturnsSetRequestedRunTargetWithPayloadAndCompletionSlot)
{
    RecordProperty(
        "Description",
        "Verify a pushed SetRequestedRunTarget event is returned with its run_target and CompletionSlot pointer "
        "intact.");
    CompletionSlot<Result<void>> slot;
    const IdentifierHash target{"RunTargetA"};
    constexpr bool FORCE_ACTIVATION = true;
    EXPECT_TRUE(queue_.push(SetRequestedRunTarget{target, &slot, FORCE_ACTIVATION}));

    auto event = queue_.getNextEvent();
    ASSERT_TRUE(event.has_value());
    ASSERT_TRUE(std::holds_alternative<SetRequestedRunTarget>(*event));
    const auto& set_target = std::get<SetRequestedRunTarget>(*event);
    EXPECT_EQ(set_target.run_target, target);
    EXPECT_EQ(set_target.completion, &slot);
    EXPECT_EQ(set_target.forced, FORCE_ACTIVATION);
}

TEST_F(ComponentEventQueueTest, GetOverflowStaysFalseUnderNormalUsage)
{
    RecordProperty("Description", "Verify getOverflow() stays false when events are pushed and drained normally.");
    EXPECT_TRUE(queue_.push(ActivationSuccessful{IdentifierHash{"process"}}));
    static_cast<void>(queue_.getNextEvent());
    EXPECT_FALSE(queue_.getOverflow());
}

TEST_F(ComponentEventQueueTest, GetOverflowBecomesTrueOnceQueueIsFull)
{
    RecordProperty(
        "Description",
        "Verify getOverflow() becomes true once a push is dropped because the queue is full, "
        "mirroring how ProcessGroupManager::run() detects lost events.");
    for (std::size_t i = 0U; i < queue_.capacity(); ++i)
    {
        EXPECT_TRUE(queue_.push(ActivationSuccessful{IdentifierHash{"process"}}));
    }
    EXPECT_FALSE(queue_.getOverflow());

    // One more push while the queue is already at capacity and nobody is draining it: this
    // push is dropped immediately, flagging overflow.
    EXPECT_FALSE(queue_.push(ActivationSuccessful{IdentifierHash{"process"}}));
    EXPECT_TRUE(queue_.getOverflow());
}

TEST_F(ComponentEventQueueTest, StopFailsWaitForEventsOnEmptyQueue)
{
    RecordProperty(
        "Description",
        "Verify stop() causes a subsequently-called waitForEvents() to return false, even if there's an event in the "
        "queue");
    EXPECT_TRUE(queue_.push(ActivationSuccessful{IdentifierHash{"process"}}));
    queue_.stop();
    EXPECT_FALSE(queue_.waitForEvents(std::chrono::milliseconds{0}));
}

TEST_F(ComponentEventQueueTest, GetNextEventStillDrainsQueuedEventsAfterStop)
{
    RecordProperty(
        "Description",
        "Verify that events pushed before stop() was called are not silently discarded -- "
        "getNextEvent() must still be able to drain them during shutdown.");
    EXPECT_TRUE(queue_.push(ActivationSuccessful{IdentifierHash{"process"}}));
    queue_.stop();

    auto event = queue_.getNextEvent();
    ASSERT_TRUE(event.has_value());
    EXPECT_TRUE(std::holds_alternative<ActivationSuccessful>(*event));
    EXPECT_FALSE(queue_.getNextEvent().has_value());
}

TEST_F(ComponentEventQueueTest, PushReturnsFalseAfterStop)
{
    RecordProperty("Description", "Verify push returns false immediately if the queue has been stopped.");
    queue_.stop();
    EXPECT_FALSE(queue_.push(ActivationSuccessful{IdentifierHash{"process"}}));
}

TEST_F(ComponentEventQueueTest, RequestedShutdownIsReturnedBeforeQueuedEvents)
{
    RecordProperty(
        "Description", "Verify a requested shutdown is returned by getNextEvent before the events already queued.");
    EXPECT_TRUE(queue_.push(ActivationSuccessful{IdentifierHash{"process"}}));
    EXPECT_TRUE(queue_.requestShutdown());

    EXPECT_TRUE(queue_.waitForEvents(std::chrono::milliseconds{0}));
    auto first = queue_.getNextEvent();
    ASSERT_TRUE(first.has_value());
    EXPECT_TRUE(std::holds_alternative<ShutdownRequested>(*first));
    auto second = queue_.getNextEvent();
    ASSERT_TRUE(second.has_value());
    EXPECT_TRUE(std::holds_alternative<ActivationSuccessful>(*second));
}

TEST_F(ComponentEventQueueTest, RequestedShutdownIsDeliveredOnlyOnce)
{
    RecordProperty("Description", "Verify only the first shutdown request is accepted and delivered.");
    EXPECT_TRUE(queue_.requestShutdown());
    EXPECT_FALSE(queue_.requestShutdown());

    auto event = queue_.getNextEvent();
    ASSERT_TRUE(event.has_value());
    EXPECT_TRUE(std::holds_alternative<ShutdownRequested>(*event));
    EXPECT_FALSE(queue_.getNextEvent().has_value());
}

TEST_F(ComponentEventQueueTest, RequestedShutdownIsDeliveredWhenQueueOverflowed)
{
    RecordProperty(
        "Description", "Verify a shutdown request is delivered even if the queue is full and has overflowed.");
    for (std::size_t i = 0U; i <= queue_.capacity(); ++i)
    {
        static_cast<void>(queue_.push(ActivationSuccessful{IdentifierHash{"process"}}));
    }
    ASSERT_TRUE(queue_.getOverflow());

    EXPECT_TRUE(queue_.requestShutdown());
    auto event = queue_.getNextEvent();
    ASSERT_TRUE(event.has_value());
    EXPECT_TRUE(std::holds_alternative<ShutdownRequested>(*event));
}

TEST_F(ComponentEventQueueTest, RequestedFastShutdownIsReturnedBeforeQueuedEvents)
{
    RecordProperty(
        "Description",
        "Verify a requested fast shutdown is returned once by getNextEvent, as FastShutdownRequested, before the "
        "events already queued.");
    EXPECT_TRUE(queue_.push(ActivationSuccessful{IdentifierHash{"process"}}));
    EXPECT_TRUE(queue_.requestFastShutdown());
    EXPECT_TRUE(queue_.isFastShutdownRequested());

    EXPECT_TRUE(queue_.waitForEvents(std::chrono::milliseconds{0}));
    auto first = queue_.getNextEvent();
    ASSERT_TRUE(first.has_value());
    EXPECT_TRUE(std::holds_alternative<FastShutdownRequested>(*first));
    auto second = queue_.getNextEvent();
    ASSERT_TRUE(second.has_value());
    EXPECT_TRUE(std::holds_alternative<ActivationSuccessful>(*second));
    EXPECT_FALSE(queue_.getNextEvent().has_value());
}

TEST_F(ComponentEventQueueTest, ShutdownRequestAfterFastShutdownRequestIsRejected)
{
    RecordProperty(
        "Description",
        "Verify that after a fast shutdown request, every further shutdown request, regular or fast, is rejected "
        "and the fast shutdown is still the one delivered.");
    EXPECT_TRUE(queue_.requestFastShutdown());
    EXPECT_FALSE(queue_.requestFastShutdown());
    EXPECT_FALSE(queue_.requestShutdown());
    EXPECT_TRUE(queue_.isFastShutdownRequested());

    auto event = queue_.getNextEvent();
    ASSERT_TRUE(event.has_value());
    EXPECT_TRUE(std::holds_alternative<FastShutdownRequested>(*event));
    EXPECT_FALSE(queue_.getNextEvent().has_value());
}

TEST_F(ComponentEventQueueTest, FastShutdownRequestAfterShutdownRequestIsRejected)
{
    RecordProperty(
        "Description",
        "Verify that a fast shutdown request after a regular shutdown request is rejected and the regular shutdown "
        "is the one delivered.");
    EXPECT_FALSE(queue_.isFastShutdownRequested());
    EXPECT_TRUE(queue_.requestShutdown());
    EXPECT_FALSE(queue_.requestFastShutdown());
    EXPECT_FALSE(queue_.isFastShutdownRequested());

    auto event = queue_.getNextEvent();
    ASSERT_TRUE(event.has_value());
    EXPECT_TRUE(std::holds_alternative<ShutdownRequested>(*event));
    EXPECT_FALSE(queue_.getNextEvent().has_value());
}

TEST_F(ComponentEventQueueTest, RequestedShutdownWakesWaitingConsumer)
{
    RecordProperty(
        "Description", "Verify a shutdown request returns a waiting waitForEvents() call before its timeout.");
    std::thread requester([this]() {
        std::this_thread::sleep_for(std::chrono::milliseconds{50});
        static_cast<void>(queue_.requestShutdown());
    });

    const auto start = std::chrono::steady_clock::now();
    const bool has_event = queue_.waitForEvents(std::chrono::seconds{10});
    const auto elapsed = std::chrono::steady_clock::now() - start;
    requester.join();

    EXPECT_TRUE(has_event);
    EXPECT_LT(elapsed, std::chrono::seconds{5});
}

}  // namespace score::mw::lifecycle::internal
