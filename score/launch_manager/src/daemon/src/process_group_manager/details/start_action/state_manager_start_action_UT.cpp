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

#include "score/mw/launch_manager/process_group_manager/details/start_action/mock_start_action.hpp"
#include "score/mw/launch_manager/process_group_manager/details/start_action/state_manager_start_action.hpp"
#include "score/mw/launch_manager/process_group_manager/mock_component.hpp"
#include "score/mw/launch_manager/process_group_manager/mock_control_service.hpp"
#include "score/mw/lifecycle/execution_error.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <memory>

namespace score::mw::lifecycle::internal
{
namespace
{

using namespace ::testing;

class StateManagerStartActionTest : public Test
{
  protected:
    /// @brief Create the action under test; @p inner_ must have been given its expectations.
    std::unique_ptr<StateManagerStartAction> makeSut()
    {
        return std::make_unique<StateManagerStartAction>(std::move(inner_), control_service_);
    }

    std::unique_ptr<StrictMock<MockStartAction>> inner_ = std::make_unique<StrictMock<MockStartAction>>();
    StrictMock<MockControlService> control_service_;
    NiceMock<MockComponent> component_;
};

TEST_F(StateManagerStartActionTest, StartOffersServiceAndThenStartsInnerAction)
{
    const Result<StartedResource> started{StartedResource{}};
    InSequence in_sequence;
    EXPECT_CALL(control_service_, ensureOffered()).WillOnce(Return(score::Result<void>{}));
    EXPECT_CALL(*inner_, start(_, Ref(component_))).WillOnce(Return(started));

    const auto sut = makeSut();

    EXPECT_TRUE(sut->start(cpp::stop_token{}, component_).has_value());
}

TEST_F(StateManagerStartActionTest, StartReturnsResultOfInnerAction)
{
    EXPECT_CALL(control_service_, ensureOffered()).WillOnce(Return(score::Result<void>{}));
    EXPECT_CALL(*inner_, start(_, _)).WillOnce(Return(MakeUnexpected(ExecErrc::kFailed)));

    const auto sut = makeSut();
    const Result<StartedResource> result = sut->start(cpp::stop_token{}, component_);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kFailed);
}

TEST_F(StateManagerStartActionTest, StartFailsWithoutStartingInnerActionWhenServiceCannotBeOffered)
{
    EXPECT_CALL(control_service_, ensureOffered()).WillOnce(Return(MakeUnexpected(ExecErrc::kCommunicationError)));
    // The strict inner action fails the test if it is started.

    const auto sut = makeSut();
    const Result<StartedResource> result = sut->start(cpp::stop_token{}, component_);

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kGeneralError);
}

TEST_F(StateManagerStartActionTest, StartRetriesOfferingOnEveryStart)
{
    // Deciding whether the service is already offered is up to the service.
    EXPECT_CALL(control_service_, ensureOffered())
        .WillOnce(Return(MakeUnexpected(ExecErrc::kCommunicationError)))
        .WillOnce(Return(score::Result<void>{}));
    EXPECT_CALL(*inner_, start(_, _)).WillOnce(Return(Result<StartedResource>{StartedResource{}}));

    const auto sut = makeSut();

    EXPECT_FALSE(sut->start(cpp::stop_token{}, component_).has_value());
    EXPECT_TRUE(sut->start(cpp::stop_token{}, component_).has_value());
}

}  // namespace
}  // namespace score::mw::lifecycle::internal
