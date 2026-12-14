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

#include "score/mw/launch_manager/process_group_manager/details/global_recovery_action/mock_global_recovery_action.hpp"
#include "score/mw/launch_manager/process_group_manager/details/igraph.hpp"
#include "score/mw/launch_manager/process_group_manager/run_target.hpp"
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <score/stop_token.hpp>
#include <chrono>
#include <memory>
#include <utility>

namespace score::mw::lifecycle::internal
{
namespace
{

using namespace ::testing;

class MockGraph final : public IGraph
{
  public:
    MOCK_METHOD(IdentifierHash, setPendingState, (IdentifierHash, RunTargetActivationSource), (override));
    MOCK_METHOD(void, setRequestStartTime, (), (override));
    MOCK_METHOD(void, cancel, (), (override));
};

TEST(RunTargetTest, RecoverExecutesGlobalRecoveryAction)
{
    MockGraph graph;
    auto recovery_action = std::make_unique<StrictMock<MockGlobalRecoveryAction>>();
    auto* const recovery_action_ptr = recovery_action.get();
    RunTarget run_target{
        IdentifierHash{"target"}, std::chrono::milliseconds{100}, RecoveryAction{std::move(recovery_action)}};

    EXPECT_CALL(*recovery_action_ptr, recover(_, Ref(graph))).WillOnce(Return(IComponent::RequestResult::kSuccess));
    EXPECT_EQ(run_target.recover(cpp::stop_token{}, graph), IComponent::RequestResult::kSuccess);
}

TEST(RunTargetTest, RecoverRequiresGlobalRecoveryAction)
{
    MockGraph graph;
    RunTarget run_target{IdentifierHash{"target"}, std::chrono::milliseconds{100}};

    EXPECT_EQ(run_target.recover(cpp::stop_token{}, graph), IComponent::RequestResult::kFailure);
}

TEST(RunTargetTest, RecoverRejectsNullGlobalRecoveryAction)
{
    MockGraph graph;
    RunTarget run_target{
        IdentifierHash{"target"},
        std::chrono::milliseconds{100},
        RecoveryAction{std::unique_ptr<const IGlobalRecoveryAction>{}}};

    EXPECT_EQ(run_target.recover(cpp::stop_token{}, graph), IComponent::RequestResult::kFailure);
}

}  // namespace
}  // namespace score::mw::lifecycle::internal
