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

#include "score/mw/launch_manager/process_group_manager/details/switch_run_target_recovery_action/switch_run_target_recovery_action.hpp"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace score::mw::lifecycle::internal
{
namespace
{
using namespace ::testing;

class MockGraph : public IGraph
{
  public:
    MOCK_METHOD(IdentifierHash, setPendingState, (IdentifierHash, RunTargetActivationSource), (override));
    MOCK_METHOD(void, setRequestStartTime, (), (override));
    MOCK_METHOD(void, cancel, (), (override));
    MOCK_METHOD(bool, switchTo, (IdentifierHash), (override));
};

TEST(SwitchRunTargetRecoveryActionTest, GivenValidRunTarget_WhenRecovering_ThenSwitchesToConfiguredTarget)
{
    RecordProperty(
        "Description",
        "Given a switch Run Target recovery action for a valid Run Target. "
        "When the action recovers. "
        "Then the graph is asked to switch to the configured Run Target and the action succeeds.");

    // Given
    StrictMock<MockGraph> graph;
    EXPECT_CALL(graph, switchTo(IdentifierHash{"fallback"})).WillOnce(Return(true));
    const SwitchRunTargetRecoveryAction action{IdentifierHash{"fallback"}};

    // When
    const IComponent::RequestResult result = action.recover(cpp::stop_token{}, graph);

    // Then
    EXPECT_EQ(result, IComponent::RequestResult::kSuccess);
}

TEST(SwitchRunTargetRecoveryActionTest, GivenInvalidRunTarget_WhenRecovering_ThenReportsFailure)
{
    RecordProperty(
        "Description",
        "Given a switch Run Target recovery action for an invalid Run Target. "
        "When the action recovers. "
        "Then the graph rejects the switch and the action reports failure.");

    // Given
    StrictMock<MockGraph> graph;
    EXPECT_CALL(graph, switchTo(IdentifierHash{"invalid"})).WillOnce(Return(false));
    const SwitchRunTargetRecoveryAction action{IdentifierHash{"invalid"}};

    // When
    const IComponent::RequestResult result = action.recover(cpp::stop_token{}, graph);

    // Then
    EXPECT_EQ(result, IComponent::RequestResult::kFailure);
}

}  // namespace
}  // namespace score::mw::lifecycle::internal
