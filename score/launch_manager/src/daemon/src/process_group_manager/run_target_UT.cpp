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
#include "score/mw/launch_manager/process_group_manager/details/local_recovery_action/mock_local_recovery_action.hpp"
#include "score/mw/launch_manager/process_group_manager/run_target.hpp"
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <chrono>
#include <memory>

namespace score::mw::lifecycle::internal
{
namespace
{

using namespace ::testing;

TEST(RunTargetTest, GlobalRecoveryActionIsStored)
{
    auto recovery_action = std::make_shared<StrictMock<MockGlobalRecoveryAction>>();
    RunTarget run_target{IdentifierHash{"target"}, std::chrono::milliseconds{100}, RecoveryAction{recovery_action}};

    const RecoveryAction action = run_target.getRecoveryAction();
    ASSERT_TRUE(std::holds_alternative<std::shared_ptr<const IGlobalRecoveryAction>>(action));
    EXPECT_EQ(std::get<std::shared_ptr<const IGlobalRecoveryAction>>(action), recovery_action);
}

TEST(RunTargetTest, LocalRecoveryActionIsStored)
{
    auto recovery_action = std::make_shared<StrictMock<MockLocalRecoveryAction>>();
    RunTarget run_target{IdentifierHash{"target"}, std::chrono::milliseconds{100}, RecoveryAction{recovery_action}};

    const RecoveryAction action = run_target.getRecoveryAction();
    ASSERT_TRUE(std::holds_alternative<std::shared_ptr<const ILocalRecoveryAction>>(action));
    EXPECT_EQ(std::get<std::shared_ptr<const ILocalRecoveryAction>>(action), recovery_action);
}

TEST(RunTargetTest, RecoveryActionIsEmptyByDefault)
{
    RunTarget run_target{IdentifierHash{"target"}, std::chrono::milliseconds{100}};

    EXPECT_TRUE(std::holds_alternative<std::monostate>(run_target.getRecoveryAction()));
}

}  // namespace
}  // namespace score::mw::lifecycle::internal
