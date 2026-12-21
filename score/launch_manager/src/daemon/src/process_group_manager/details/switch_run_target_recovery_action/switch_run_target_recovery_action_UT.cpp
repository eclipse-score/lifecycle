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

TEST(SwitchRunTargetRecoveryActionTest, SwitchesToConfiguredTarget)
{
    StrictMock<MockGraph> graph;
    EXPECT_CALL(graph, switchTo(IdentifierHash{"fallback"})).WillOnce(Return(true));

    EXPECT_EQ(
        SwitchRunTargetRecoveryAction{IdentifierHash{"fallback"}}.recover(cpp::stop_token{}, graph),
        IComponent::RequestResult::kSuccess);
}

TEST(SwitchRunTargetRecoveryActionTest, ReportsFailureForInvalidRunTarget)
{
    StrictMock<MockGraph> graph;
    EXPECT_CALL(graph, switchTo(IdentifierHash{"invalid"})).WillOnce(Return(false));

    EXPECT_EQ(
        SwitchRunTargetRecoveryAction{IdentifierHash{"invalid"}}.recover(cpp::stop_token{}, graph),
        IComponent::RequestResult::kFailure);
}

}  // namespace
}  // namespace score::mw::lifecycle::internal
