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

#include "score/mw/launch_manager/process_group_manager/details/local_recovery_action/restart_recovery_action.hpp"

#include "score/mw/launch_manager/alive_monitor/mock_supervision_factory.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component.hpp"
#include "score/mw/launch_manager/process_group_manager/details/force_stop_action/mock_force_stop_action.hpp"
#include "score/mw/launch_manager/process_group_manager/details/ready_condition/mock_ready_condition.hpp"
#include "score/mw/launch_manager/process_group_manager/details/start_action/mock_start_action.hpp"
#include "score/mw/launch_manager/process_group_manager/details/stop_action/mock_stop_action.hpp"
#include "score/mw/launch_manager/process_group_manager/mock_component.hpp"
#include "score/mw/lifecycle/execution_error.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <score/jthread.hpp>
#include <score/stop_token.hpp>

#include <chrono>
#include <memory>
#include <thread>

namespace score::mw::lifecycle::internal
{
namespace
{
using namespace ::testing;

TEST(RestartRecoveryActionTest, ForwardsStopToken)
{
    StrictMock<MockComponent> component;
    cpp::stop_source stop_source;
    EXPECT_CALL(component, activate(_)).WillOnce(Invoke([&stop_source](cpp::stop_token token) {
        EXPECT_FALSE(token.stop_requested());
        stop_source.request_stop();
        EXPECT_TRUE(token.stop_requested());
        return IComponent::RequestResult::kSuccess;
    }));

    static_cast<void>(RestartRecoveryAction{}.recover(stop_source.get_token(), component));
}

class RestartRecoveryActionResultTest : public TestWithParam<IComponent::RequestResult>
{
};

TEST_P(RestartRecoveryActionResultTest, ForwardsActivationResult)
{
    StrictMock<MockComponent> component;
    EXPECT_CALL(component, activate(_)).WillOnce(Return(GetParam()));

    EXPECT_EQ(RestartRecoveryAction{}.recover(cpp::stop_token{}, component), GetParam());
}

INSTANTIATE_TEST_SUITE_P(
    ActivationResults,
    RestartRecoveryActionResultTest,
    Values(
        IComponent::RequestResult::kSuccess,
        IComponent::RequestResult::kTimeout,
        IComponent::RequestResult::kFailure));

TEST(RestartRecoveryActionTest, RetriesFailedActivationAfterUnexpectedTermination)
{
    const ProcessHandle initial_handle{42, nullptr};
    const ProcessHandle restarted_handle{43, nullptr};
    NiceMock<MockSupervisionFactory> factory;
    auto start_action = std::make_unique<MockStartAction>();
    EXPECT_CALL(*start_action, start(_, _))
        .WillOnce(Return(Result<StartedResource>{StartedResource{initial_handle}}))
        .WillOnce(Return(Result<StartedResource>{StartedResource{restarted_handle}}))
        .WillOnce(Return(Result<StartedResource>{StartedResource{restarted_handle}}));

    auto stop_action = std::make_unique<MockStopAction>();
    auto* const stop_action_ptr = stop_action.get();
    auto ready_condition = std::make_unique<NiceMock<MockReadyCondition>>();
    EXPECT_CALL(*ready_condition, wait(_, _, _))
        .WillOnce(Return(Result<void>{}))
        .WillOnce(Return(Result<void>{MakeUnexpected(ExecErrc::kGeneralError)}))
        .WillOnce(Return(Result<void>{}));

    auto config = std::make_shared<configuration::ComponentConfig>();
    config->deployment_config.activation_attempts = 2U;
    config->deployment_config.ready_timeout_ms = 3600000U;
    configuration::ProcessConfig process{};
    process.shutdown_timeout_ms = 3600000U;
    config->process = std::move(process);
    auto recovery_action = std::make_shared<const RestartRecoveryAction>();
    Component component(
        std::move(start_action),
        std::move(stop_action),
        std::make_unique<StrictMock<MockForceStopAction>>(),
        std::move(ready_condition),
        RecoveryAction{recovery_action},
        factory,
        std::move(config));

    cpp::jthread termination_thread;
    EXPECT_CALL(*stop_action_ptr, stop(_, _))
        .WillOnce(Invoke([&component, &termination_thread](cpp::stop_token, const Handle& handle) {
            termination_thread = cpp::jthread{[&component, handle] {
                EXPECT_EQ(component.tryHandleTermination(handle, 0), IComponent::TerminationResult::kIgnore);
            }};
            return Result<IComponent::RequestResult>{IComponent::RequestResult::kSuccess};
        }));

    ASSERT_EQ(component.activate(cpp::stop_token{}), IComponent::RequestResult::kSuccess);
    IComponent::TerminationResult termination_result{};
    std::thread crash_thread([&] {
        termination_result = component.tryHandleTermination(initial_handle, 1);
    });
    crash_thread.join();
    ASSERT_EQ(termination_result, IComponent::TerminationResult::kFailure);
    ASSERT_FALSE(component.active());

    EXPECT_EQ(recovery_action->recover(cpp::stop_token{}, component), IComponent::RequestResult::kSuccess);
    EXPECT_TRUE(component.active());
}
}  // namespace
}  // namespace score::mw::lifecycle::internal
