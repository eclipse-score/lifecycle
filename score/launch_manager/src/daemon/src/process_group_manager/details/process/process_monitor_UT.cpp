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

#include "score/mw/launch_manager/process_group_manager/details/local_recovery_action/mock_local_recovery_action.hpp"
#include "score/mw/launch_manager/process_group_manager/details/mock_component_event_queue.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/process_monitor.hpp"
#include "score/mw/launch_manager/process_group_manager/mock_component.hpp"
#include <gmock/gmock.h>
#include <gtest/gtest.h>

using namespace testing;
using namespace score::mw::lifecycle::internal;

const score::mw::lifecycle::IdentifierHash kDefaultIdentifier{"Process"};

class ProcessMonitorTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "interface-test");
        RecordProperty("DerivationTechnique", "explorative-testing");

        ON_CALL(mock_component_, getIdentifier).WillByDefault(Return(kDefaultIdentifier));
    }

    MockComponentEventQueue mock_queue_{};
    ProcessMonitor process_monitor_{mock_queue_};
    MockComponent mock_component_{};
    score::cpp::stop_source stop_source_{};
};

TEST_F(ProcessMonitorTest, DoWorkNormalActivation)
{
    RecordProperty("Description", "Verify that the process monitor activates components during activate tasks");
    // Given a valid activate task
    // Then
    EXPECT_CALL(mock_component_, activate).WillOnce(Return(IComponent::RequestResult::kSuccess));
    EXPECT_CALL(
        mock_queue_,
        push(VariantWith<ActivationSuccessful>(Field(&ActivationSuccessful::node_identifier, kDefaultIdentifier))))
        .Times(1);
    // When
    process_monitor_.doWork(ComponentTask{ComponentTaskType::kActivate, mock_component_, stop_source_.get_token()});
}

TEST_F(ProcessMonitorTest, DoWorkNormalDeactivation)
{
    RecordProperty("Description", "Verify that the process monitor deactivates components during deactivate tasks");
    // Given a valid activate task
    // Then
    EXPECT_CALL(mock_component_, deactivate).WillOnce(Return(IComponent::RequestResult::kSuccess));
    EXPECT_CALL(
        mock_queue_,
        push(VariantWith<DeactivationComplete>(Field(&DeactivationComplete::node_identifier, kDefaultIdentifier))))
        .Times(1);
    // When
    process_monitor_.doWork(ComponentTask{ComponentTaskType::kDeactivate, mock_component_, stop_source_.get_token()});
}

TEST_F(ProcessMonitorTest, TerminatedUnexpectedly)
{
    RecordProperty(
        "Description",
        "Verify that the process monitor sends the correct event when a termination is not handled by the component");

    // Given a terminated signal on a component that is not expected to terminate:
    // Then
    const Handle terminated = ProcessHandle{42, nullptr};
    EXPECT_CALL(
        mock_component_,
        tryHandleTermination(
            Truly([&terminated](const Handle& h) {
                return isSameResource(h, terminated);
            }),
            0))
        .WillOnce(Return(IComponent::TerminationResult::kFailure));
    EXPECT_CALL(
        mock_queue_,
        push(VariantWith<UnexpectedTermination>(Field(&UnexpectedTermination::node_identifier, kDefaultIdentifier))))
        .Times(1);

    process_monitor_.terminated(mock_component_, terminated, 0);
}

TEST_F(ProcessMonitorTest, ActivationFailed)
{
    RecordProperty(
        "Description",
        "Verify that when a component activation fails, the correct error and data is pushed to the event queue");

    // Given a task that will fail to activate
    auto errc = IComponent::RequestResult::kTimeout;
    // Then
    EXPECT_CALL(mock_component_, activate).WillOnce(Return(errc));
    EXPECT_CALL(mock_queue_, push(VariantWith<ActivationFailed>(Field(&ActivationFailed::reason, errc)))).Times(1);
    // When
    process_monitor_.doWork(ComponentTask{ComponentTaskType::kActivate, mock_component_, stop_source_.get_token()});
}

TEST_F(ProcessMonitorTest, FailedDeactivationIsReportedAsComplete)
{
    RecordProperty(
        "Description",
        "Verify that a failed deactivation is still reported as complete, so that the graph's job accounting "
        "finishes");

    // Given a task that will fail to deactivate
    // Then
    EXPECT_CALL(mock_component_, deactivate).WillOnce(Return(IComponent::RequestResult::kFailure));
    EXPECT_CALL(
        mock_queue_,
        push(VariantWith<DeactivationComplete>(Field(&DeactivationComplete::node_identifier, kDefaultIdentifier))))
        .Times(1);
    // When
    process_monitor_.doWork(ComponentTask{ComponentTaskType::kDeactivate, mock_component_, stop_source_.get_token()});
}

TEST_F(ProcessMonitorTest, DoWorkSuccessfulRecovery)
{
    RecordProperty(
        "Description", "Verify that a successful recover task pushes ComponentRecoverySuccessful to the event queue");

    auto recovery_action = std::make_shared<StrictMock<MockLocalRecoveryAction>>();
    EXPECT_CALL(*recovery_action, recover(_, Ref(mock_component_)))
        .WillOnce(Return(IComponent::RequestResult::kSuccess));
    EXPECT_CALL(
        mock_queue_,
        push(
            VariantWith<ComponentRecoverySuccessful>(
                Field(&ComponentRecoverySuccessful::node_identifier, kDefaultIdentifier))))
        .Times(1);

    process_monitor_.doWork(
        ComponentTask{ComponentTaskType::kRecover, mock_component_, stop_source_.get_token(), recovery_action});
}

TEST_F(ProcessMonitorTest, DoWorkFailedRecovery)
{
    RecordProperty(
        "Description",
        "Verify that a failed recover task pushes ComponentRecoveryFailed with the failure reason to the event queue");

    auto errc = IComponent::RequestResult::kTimeout;
    auto recovery_action = std::make_shared<StrictMock<MockLocalRecoveryAction>>();
    EXPECT_CALL(*recovery_action, recover(_, Ref(mock_component_))).WillOnce(Return(errc));
    EXPECT_CALL(
        mock_queue_,
        push(
            VariantWith<ComponentRecoveryFailed>(AllOf(
                Field(&ComponentRecoveryFailed::node_identifier, kDefaultIdentifier),
                Field(&ComponentRecoveryFailed::reason, errc)))))
        .Times(1);

    process_monitor_.doWork(
        ComponentTask{ComponentTaskType::kRecover, mock_component_, stop_source_.get_token(), recovery_action});
}

TEST_F(ProcessMonitorTest, DoWorkRecoveryCancelledWhileRunning)
{
    RecordProperty(
        "Description",
        "Verify that a recover task that fails after its stop token was stopped pushes JobSkipped instead of "
        "ComponentRecoveryFailed");

    auto recovery_action = std::make_shared<StrictMock<MockLocalRecoveryAction>>();
    EXPECT_CALL(*recovery_action, recover(_, Ref(mock_component_))).WillOnce(InvokeWithoutArgs([this]() {
        stop_source_.request_stop();
        return IComponent::RequestResult::kFailure;
    }));
    EXPECT_CALL(mock_queue_, push(VariantWith<JobSkipped>(Field(&JobSkipped::node_identifier, kDefaultIdentifier))))
        .Times(1);

    process_monitor_.doWork(
        ComponentTask{ComponentTaskType::kRecover, mock_component_, stop_source_.get_token(), recovery_action});
}
