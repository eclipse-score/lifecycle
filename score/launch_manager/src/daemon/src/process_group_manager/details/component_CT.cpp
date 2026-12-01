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

#include "score/mw/launch_manager/alive_monitor/mock_supervision_factory.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component.hpp"
#include "score/mw/launch_manager/process_group_manager/details/force_stop_action/mock_force_stop_action.hpp"
#include "score/mw/launch_manager/process_group_manager/details/ready_condition/mock_ready_condition.hpp"
#include "score/mw/launch_manager/process_group_manager/details/start_action/mock_start_action.hpp"
#include "score/mw/launch_manager/process_group_manager/details/stop_action/mock_stop_action.hpp"
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <score/jthread.hpp>
#include <score/stop_token.hpp>
#include <chrono>
#include <memory>

namespace score::mw::lifecycle::internal
{
namespace
{

using namespace ::testing;

const ProcessHandle kHandle = ProcessHandle{42, nullptr};

/// @brief A timeout which never expires during a test run. Tests which must not time out use it
///        and check the result instead of measuring time.
constexpr std::chrono::milliseconds kNeverExpires{std::chrono::hours{1}};

class ComponentShutdownTest : public Test
{
  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "component-test");
        RecordProperty("DerivationTechnique", "equivalence-classes");
        RecordProperty(
            "FullyVerifies", "comp_req__launch_man__graceful_p_shutd, comp_req__launch_man__instant_p_shutd");
        RecordProperty("PartiallyVerifies", "feat_req__lifecycle__process_termination");
    }

    /// @brief Creates the component with the start and RC mocks. Uses
    ///        the `stop_action_` and `force_stop_action_`.
    /// @return void and sets `component_`.
    void createComponent(std::chrono::milliseconds shutdown_timeout)
    {
        auto start_action = std::make_unique<MockStartAction>();
        EXPECT_CALL(*start_action, start(_, _))
            .WillOnce(Return(Result<StartedResource>{StartedResource{Handle{kHandle}}}));

        auto stop_action = std::make_unique<StrictMock<MockStopAction>>();
        stop_action_ = stop_action.get();

        auto force_stop_action = std::make_unique<StrictMock<MockForceStopAction>>();
        force_stop_action_ = force_stop_action.get();

        auto config = std::make_shared<configuration::ComponentConfig>();
        config->deployment_config.ready_timeout_ms = static_cast<std::uint32_t>(kNeverExpires.count());
        config->deployment_config.shutdown_timeout_ms = static_cast<std::uint32_t>(shutdown_timeout.count());

        component_ = std::make_unique<Component>(
            std::move(start_action),
            std::move(stop_action),
            std::move(force_stop_action),
            std::make_unique<NiceMock<MockReadyCondition>>(),
            factory_,
            std::move(config));

        ASSERT_EQ(component_->activate(cpp::stop_token{}), IComponent::RequestResult::kSuccess);
    }

    /// @brief An action which succeeds, and reports the termination of the resource from another thread.
    /// @details The reporting thread blocks until the component releases its lock while it waits for the
    ///          termination, like the OsHandler thread does.
    auto succeedsAndTerminates()
    {
        return [this](cpp::stop_token, const Handle& handle) {
            termination_thread_ = cpp::jthread{[this, handle] {
                EXPECT_EQ(component_->tryHandleTermination(handle, 0), IComponent::TerminationResult::kIgnore);
            }};
            return Result<IComponent::RequestResult>{IComponent::RequestResult::kSuccess};
        };
    }

    /// @brief An action which succeeds but has no effect on the resource, like SIGTERM for a process
    ///        which ignores it. The time of the call is recorded.
    auto succeedsButIsIgnored(std::chrono::steady_clock::time_point& called_at)
    {
        return [&called_at](cpp::stop_token, const Handle&) {
            called_at = std::chrono::steady_clock::now();
            return Result<IComponent::RequestResult>{IComponent::RequestResult::kSuccess};
        };
    }

    /// @brief Mock of the component factory.
    NiceMock<MockSupervisionFactory> factory_;

    /// @brief The stop action to use.
    MockStopAction* stop_action_{nullptr};

    /// @brief The force stop action to use.
    MockForceStopAction* force_stop_action_{nullptr};

    /// @brief The component used for the test.
    std::unique_ptr<Component> component_;

    /// @brief Declared after component_, so that it is joined before the component is destroyed.
    cpp::jthread termination_thread_;
};

TEST_F(ComponentShutdownTest, GracefulShutdown_ForceStopOnlyAfterShutdownTimeout)
{
    RecordProperty(
        "Description",
        "Given an active component configured with shutdown_timeout_ms > 0 "
        "which ignores the stop request, when it is deactivated, then the stop "
        "action is called first, the force stop action is called only after at "
        "least shutdown_timeout_ms.");

    constexpr std::chrono::milliseconds kShutdownTimeout{5};
    createComponent(kShutdownTimeout);

    std::chrono::steady_clock::time_point stop_called_at;
    std::chrono::steady_clock::time_point force_stop_called_at;

    {
        // check that first the normal stop happens
        const InSequence sequence;
        EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(succeedsButIsIgnored(stop_called_at));

        // then we force stop
        EXPECT_CALL(*force_stop_action_, forceStop(_, _))
            .WillOnce(DoAll(
                InvokeWithoutArgs([&force_stop_called_at] {
                    force_stop_called_at = std::chrono::steady_clock::now();
                }),
                Invoke(succeedsAndTerminates())));
    }

    const IComponent::RequestResult result = component_->deactivate(cpp::stop_token{});

    EXPECT_EQ(result, IComponent::RequestResult::kSuccess);

    // check we waited *at least* the kShutdownTimeout
    EXPECT_GE(force_stop_called_at - stop_called_at, kShutdownTimeout);
    EXPECT_FALSE(component_->active());
}

TEST_F(ComponentShutdownTest, GracefulShutdown_ResourceTerminatesInTime_NoForceStop)
{
    RecordProperty(
        "Description",
        "Given a component with shutdown_timeout_ms > 0 if the stop request "
        "succeeds, then the force stop is not called.");

    createComponent(kNeverExpires);

    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Invoke(succeedsAndTerminates()));
    EXPECT_CALL(*force_stop_action_, forceStop(_, _)).Times(0);

    const IComponent::RequestResult result = component_->deactivate(cpp::stop_token{});

    EXPECT_EQ(result, IComponent::RequestResult::kSuccess);
    EXPECT_FALSE(component_->active());
}

TEST_F(ComponentShutdownTest, ImmediateShutdown_ForceStopWithoutWaitingForShutdownTimeout)
{
    RecordProperty(
        "Description",
        "Given a component with shutdown_timeout_ms == 0, it does not call the "
        "stop action and only calls the force stop action.");

    createComponent(std::chrono::milliseconds{0});

    EXPECT_CALL(*stop_action_, stop(_, _)).Times(0);
    EXPECT_CALL(*force_stop_action_, forceStop(_, _)).WillOnce(Invoke(succeedsAndTerminates()));

    const IComponent::RequestResult result = component_->deactivate(cpp::stop_token{});

    EXPECT_EQ(result, IComponent::RequestResult::kSuccess);
    EXPECT_FALSE(component_->active());
}

}  // namespace
}  // namespace score::mw::lifecycle::internal
