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

#include "score/mw/launch_manager/alive_monitor/mock_alive_supervision_handle.hpp"
#include "score/mw/launch_manager/alive_monitor/mock_supervision_factory.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component.hpp"
#include "score/mw/launch_manager/process_group_manager/details/force_stop_action/mock_force_stop_action.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process_launcher.hpp"
#include "score/mw/launch_manager/process_group_manager/details/ready_condition/mock_ready_condition.hpp"
#include "score/mw/launch_manager/process_group_manager/details/ready_condition/process_terminated_ready_condition.hpp"
#include "score/mw/launch_manager/process_group_manager/details/ready_condition/report_running_ready_condition.hpp"
#include "score/mw/launch_manager/process_group_manager/details/start_action/mock_start_action.hpp"
#include "score/mw/launch_manager/process_group_manager/details/stop_action/mock_stop_action.hpp"
#include "score/mw/launch_manager/process_group_manager/mock_iprocess.hpp"
#include "score/mw/lifecycle/execution_error.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <score/jthread.hpp>
#include <score/stop_token.hpp>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <future>
#include <memory>
#include <string_view>
#include <thread>

namespace score::mw::lifecycle::internal
{
namespace
{

using namespace ::testing;

using RequestResult = IComponent::RequestResult;
using TerminationResult = IComponent::TerminationResult;

const ProcessHandle mock_handle = ProcessHandle{42, nullptr};

/// @brief Handle of the resource after the component was started again.
const ProcessHandle restarted_handle = ProcessHandle{43, nullptr};

/// @brief A timeout which never expires during a test run. Tests which must not time out use it
///        and check the result instead of measuring time, so they cannot become flaky on slow machines.
///        An unwanted wait shows up as a hanging test, never as a flake.
constexpr std::chrono::milliseconds kNeverExpires{std::chrono::hours{1}};

const cpp::stop_source mock_stop_source;
const cpp::stop_token mock_stop_token = mock_stop_source.get_token();

void expect_mock_handle(const Handle handle)
{
    EXPECT_EQ(std::get<ProcessHandle>(handle).pid, mock_handle.pid);
}

TerminationResult
terminateFromOtherThread(Component& component, const int32_t status, const Handle& terminated = mock_handle)
{
    // Termination notifications come from another thread in reality, so
    // replacate it in the test to catch concurrency problems.

    TerminationResult result;
    std::thread termination_thread([&component, &result, &terminated, status]() {
        result = component.tryHandleTermination(terminated, status);
    });
    termination_thread.join();
    return result;
}

/// @brief Configuration with the given shutdown timeout, and a ready timeout which never expires.
std::shared_ptr<configuration::ComponentConfig> configWithShutdownTimeout(std::chrono::milliseconds timeout)
{
    auto config = std::make_shared<configuration::ComponentConfig>();
    config->deployment_config.ready_timeout_ms = static_cast<uint32_t>(kNeverExpires.count());
    config->deployment_config.shutdown_timeout_ms = static_cast<uint32_t>(timeout.count());
    return config;
}

/// @brief Configuration of a self-terminating component.
std::shared_ptr<configuration::ComponentConfig> selfTerminatingConfig()
{
    auto config = configWithShutdownTimeout(kNeverExpires);
    config->component_properties.application_profile.is_self_terminating = true;
    return config;
}

/// @brief Configuration of a supervised component.
std::shared_ptr<configuration::ComponentConfig> supervisedConfig()
{
    auto config = configWithShutdownTimeout(kNeverExpires);
    config->component_properties.application_profile.application_type =
        configuration::ApplicationType::ReportingAndSupervised;
    config->component_properties.application_profile.alive_supervision = configuration::ComponentAliveSupervision{};
    return config;
}

/// @brief Configuration of a supervised, self-terminating component.
std::shared_ptr<configuration::ComponentConfig> supervisedSelfTerminatingConfig()
{
    auto config = supervisedConfig();
    config->component_properties.application_profile.is_self_terminating = true;
    return config;
}

/// @brief Configuration which retries a failed activation @p retries times.
std::shared_ptr<configuration::ComponentConfig> configWithRetries(std::uint8_t retries)
{
    auto config = configWithShutdownTimeout(kNeverExpires);
    config->deployment_config.activation_retry_attempts = retries;
    return config;
}

const auto kStartsProcess = Return(Result<StartedResource>{StartedResource{mock_handle}});
const auto kRestartsProcess = Return(Result<StartedResource>{StartedResource{restarted_handle}});
const auto kStartsEmptyHandle = Return(Result<StartedResource>{StartedResource{EmptyHandle{}}});
const auto kReady = Return(Result<void>{});

/// @brief Start whose process exited with @p status before it was tracked.
auto startsAlreadyExitedProcess(int32_t status)
{
    return Return(Result<StartedResource>{StartedResource{mock_handle, status}});
}

auto startFails()
{
    return Return(Result<StartedResource>{MakeUnexpected(ExecErrc::kGeneralError)});
}

/// @brief Outcome of a wait for a ready condition which is not met.
Result<void> notReady(ExecErrc error = ExecErrc::kGeneralError)
{
    return Result<void>{MakeUnexpected(error)};
}

auto readyFails()
{
    return Return(notReady());
}

auto readyTimesOut()
{
    return Return(notReady(ExecErrc::kTimeout));
}

/// @brief Expects one stop of an already terminated process, which must not be asked to terminate again.
void expectStopOfDeadProcess(MockStopAction& stop_action)
{
    EXPECT_CALL(stop_action, stop(_, _)).WillOnce(Invoke([](cpp::stop_token, const Handle& handle) {
        EXPECT_FALSE(isAlive(handle));
        return Result<RequestResult>{RequestResult::kSuccess};
    }));
}

/// @brief Provides the mocks which the component under test is created from.
/// @details The stop and force stop actions are strict, so that a test fails if the resource is stopped
///          unexpectedly. The ready condition is met by default.
class ComponentTest : public Test
{
  protected:
    /// @brief Creates the component under test from the mocks of the fixture.
    /// @details The constructor already sets up alive supervision, so the supervision factory must be
    ///          prepared before.
    Component& createComponent(
        std::shared_ptr<configuration::ComponentConfig> config = configWithShutdownTimeout(kNeverExpires))
    {
        component_ = std::make_unique<Component>(
            std::move(start_action_owner_),
            std::move(stop_action_owner_),
            std::move(force_stop_action_owner_),
            std::move(ready_condition_owner_),
            factory_,
            std::move(config));
        return *component_;
    }

    /// @brief A stop or force stop action which returns @p action_result and reports the termination of the
    ///        resource it was called with, with status 0, from another thread.
    /// @details The reporting thread blocks until the component releases its lock while it waits for the
    ///          termination, like the OsHandler thread does.
    auto reportTerminationLater(RequestResult action_result = RequestResult::kSuccess)
    {
        return [this, action_result](cpp::stop_token, const Handle& handle) {
            // Assigning joins a thread started by a previous call.
            termination_thread_ = cpp::jthread{[this, handle] {
                EXPECT_EQ(component_->tryHandleTermination(handle, 0), TerminationResult::kIgnore);
            }};
            return Result<RequestResult>{action_result};
        };
    }

    /// @brief A wait for the ready condition during which the resource @p terminated terminates with @p status.
    ///        The termination is expected to be ignored, the wait then ends with @p outcome.
    auto terminateWhileWaiting(int32_t status, Result<void> outcome = {}, Handle terminated = mock_handle)
    {
        return Invoke([this, status, outcome, terminated](cpp::stop_token, const Handle&, std::chrono::milliseconds) {
            EXPECT_EQ(terminateFromOtherThread(*component_, status, terminated), TerminationResult::kIgnore);
            return outcome;
        });
    }

    /// @brief Makes the factory hand out a working alive supervision, whose (de)activation succeeds by default.
    NiceMock<MockAliveSupervisionHandle>* provideSupervision()
    {
        auto handle = std::make_unique<NiceMock<MockAliveSupervisionHandle>>();
        NiceMock<MockAliveSupervisionHandle>* const supervision = handle.get();
        ON_CALL(*supervision, getConnectionId()).WillByDefault(Return(std::string_view{"/test_path"}));
        ON_CALL(*supervision, activateSupervision(_)).WillByDefault(Return(true));
        ON_CALL(*supervision, deactivateSupervision(_)).WillByDefault(Return(true));
        ON_CALL(factory_, constructSupervision(_, _, _))
            .WillByDefault(Return(ByMove(std::unique_ptr<IAliveSupervisionHandle>{std::move(handle)})));
        return supervision;
    }

    NiceMock<MockSupervisionFactory> factory_;

    // Owned by the fixture until the component is created, so they are declared before the pointers to them.
    std::unique_ptr<MockStartAction> start_action_owner_{std::make_unique<MockStartAction>()};
    std::unique_ptr<StrictMock<MockStopAction>> stop_action_owner_{std::make_unique<StrictMock<MockStopAction>>()};
    std::unique_ptr<StrictMock<MockForceStopAction>> force_stop_action_owner_{
        std::make_unique<StrictMock<MockForceStopAction>>()};
    std::unique_ptr<NiceMock<MockReadyCondition>> ready_condition_owner_{
        std::make_unique<NiceMock<MockReadyCondition>>()};

    MockStartAction* const start_action_{start_action_owner_.get()};
    StrictMock<MockStopAction>* const stop_action_{stop_action_owner_.get()};
    StrictMock<MockForceStopAction>* const force_stop_action_{force_stop_action_owner_.get()};
    NiceMock<MockReadyCondition>* const ready_condition_{ready_condition_owner_.get()};

    std::unique_ptr<Component> component_;

    // Declared after the component, so that it is joined before the component is destroyed.
    cpp::jthread termination_thread_;
};

TEST_F(ComponentTest, StopActionCalled)
{
    RecordProperty(
        "Description",
        "Given an active component with a running process. "
        "When it is deactivated. "
        "Then the stop action is called with the handle of the started process.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*stop_action_, stop(_, _))
        .WillOnce(DoAll(WithArg<1>(Invoke(expect_mock_handle)), Invoke(reportTerminationLater())));
    Component& component = createComponent();

    static_cast<void>(component.activate(cpp::stop_token{}));
    static_cast<void>(component.deactivate(mock_stop_token));
}

TEST_F(ComponentTest, DeactivateReturnsSuccessWhenStopActionReturnsSuccess)
{
    RecordProperty(
        "Description",
        "Given an active component. "
        "When it is deactivated, the stop action succeeds and the termination is reported. "
        "Then deactivation succeeds.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Invoke(reportTerminationLater()));
    Component& component = createComponent();

    static_cast<void>(component.activate(cpp::stop_token{}));
    const auto result = component.deactivate(mock_stop_token);

    ASSERT_EQ(result, RequestResult::kSuccess);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, ReadyConditionWaitsWithConfiguredReadyTimeout)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "interface-analysis");
    RecordProperty(
        "Description",
        "Given a component configured with a ready timeout. "
        "When the component is activated. "
        "Then the ready condition is waited for with the configured ready timeout.");

    auto config = configWithShutdownTimeout(kNeverExpires);
    config->deployment_config.ready_timeout_ms = 1234U;

    InSequence sequence;
    EXPECT_CALL(*ready_condition_, prepare());
    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*ready_condition_, wait(_, _, std::chrono::milliseconds{1234})).WillOnce(kReady);
    Component& component = createComponent(std::move(config));

    EXPECT_EQ(component.activate(mock_stop_token), RequestResult::kSuccess);
}

TEST_F(ComponentTest, ReadyConditionPreparedBeforeStart)
{
    RecordProperty(
        "Description",
        "Given a component. "
        "When it is activated. "
        "Then the ready condition is prepared before the resource is started, and waited on afterwards.");

    InSequence sequence;
    EXPECT_CALL(*ready_condition_, prepare());
    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*ready_condition_, wait(_, _, _)).WillOnce(kReady);
    Component& component = createComponent();

    EXPECT_EQ(component.activate(mock_stop_token), RequestResult::kSuccess);
}

TEST_F(ComponentTest, ReadyConditionTimeoutReturnsTimeout)
{
    RecordProperty(
        "Description",
        "Given a component whose ready condition times out. "
        "When it is activated. "
        "Then activation returns kTimeout.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*ready_condition_, wait(_, _, _)).WillOnce(readyTimesOut());
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Invoke(reportTerminationLater()));
    Component& component = createComponent();

    EXPECT_EQ(component.activate(mock_stop_token), RequestResult::kTimeout);
}

TEST_F(ComponentTest, ReadyConditionErrorReturnsFailure)
{
    RecordProperty(
        "Description",
        "Given a component whose ready condition fails with an error other than a timeout. "
        "When it is activated. "
        "Then activation returns kFailure.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*ready_condition_, wait(_, _, _)).WillOnce(readyFails());
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Invoke(reportTerminationLater()));
    Component& component = createComponent();

    EXPECT_EQ(component.activate(mock_stop_token), RequestResult::kFailure);
}

TEST_F(ComponentTest, TerminationWhileStartingIsReportedToReadyCondition)
{
    RecordProperty(
        "Description",
        "Given a component waiting for its ready condition. "
        "When the resource terminates. "
        "Then the termination and its exit status are reported to the ready condition.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    // The failed activation cleans up the process, which has already terminated.
    expectStopOfDeadProcess(*stop_action_);
    EXPECT_CALL(*ready_condition_, handleTermination(_, 3)).WillOnce(Invoke([](const Handle& handle, int32_t) {
        // The handle is already invalidated, the resource is gone.
        EXPECT_FALSE(isAlive(handle));
    }));
    EXPECT_CALL(*ready_condition_, wait(_, _, _)).WillOnce(terminateWhileWaiting(3, notReady()));
    Component& component = createComponent(selfTerminatingConfig());

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kFailure);
}

TEST_F(ComponentTest, TerminationWhileReadyIsNotReportedToReadyCondition)
{
    RecordProperty(
        "Description",
        "Given an active component. "
        "When the resource terminates. "
        "Then the termination is not reported to the ready condition.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*ready_condition_, handleTermination(_, _)).Times(0);
    Component& component = createComponent(selfTerminatingConfig());

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_EQ(terminateFromOtherThread(component, 1), TerminationResult::kFailure);
}

TEST_F(ComponentTest, UnexpectedTerminationDuringStartupFailsActivation)
{
    RecordProperty(
        "Description",
        "Given a component which is not self-terminating and waits for its ready condition. "
        "When the resource terminates and the ready condition is met anyway. "
        "Then the termination is ignored, the stop token is not stopped and activation fails, "
        "so that only one event is reported for the activation.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    // The failed activation cleans up the process, which has already terminated.
    expectStopOfDeadProcess(*stop_action_);
    Component& component = createComponent();

    EXPECT_CALL(*ready_condition_, wait(_, _, _))
        .WillOnce(Invoke([&component](cpp::stop_token token, const Handle, std::chrono::milliseconds) {
            EXPECT_EQ(terminateFromOtherThread(component, 0), TerminationResult::kIgnore);
            EXPECT_FALSE(token.stop_requested());
            return Result<void>{};
        }));

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kFailure);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, StartActionReceivesComponentAndReadyConditionWaitsOnStartedResource)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Given an inactive component. "
        "When the component is activated. "
        "Then the start action is called with the component, so that the resource can be tracked for it, and the "
        "ready condition is waited for on the handle returned by the start action.");

    Component& component = createComponent();

    const InSequence sequence;
    EXPECT_CALL(*ready_condition_, prepare());
    EXPECT_CALL(*start_action_, start(_, Ref(component))).WillOnce(kStartsProcess);
    EXPECT_CALL(*ready_condition_, wait(_, _, _))
        .WillOnce(Invoke([](cpp::stop_token, const Handle& handle, std::chrono::milliseconds) {
            expect_mock_handle(handle);
            return Result<void>{};
        }));

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
}

TEST_F(ComponentTest, AlreadyTerminatedResourceFailsActivation)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "Given an inactive component whose resource terminates unexpectedly before it is tracked. "
        "When the component is activated and the start action reports the termination. "
        "Then the component handles the termination itself without a deadlock, the ready condition is informed "
        "before it is waited for, activation fails and the component is inactive.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(startsAlreadyExitedProcess(1));
    // The failed activation cleans up the process, which has already terminated.
    expectStopOfDeadProcess(*stop_action_);
    {
        InSequence sequence;
        EXPECT_CALL(*ready_condition_, handleTermination(_, 1));
        EXPECT_CALL(*ready_condition_, wait(_, _, _)).WillOnce(readyFails());
    }
    Component& component = createComponent();

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kFailure);
    EXPECT_FALSE(component.active());
    EXPECT_EQ(component.deactivate(cpp::stop_token{}), RequestResult::kSuccess);
}

TEST_F(ComponentTest, SelfTerminatingAlreadyExitedWithZeroIsIgnored)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Given an inactive self-terminating component whose resource exits with status 0 before it is tracked. "
        "When the component is activated and the start action reports the termination. "
        "Then the termination is ignored, the ready condition is waited for and activation succeeds.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(startsAlreadyExitedProcess(0));
    {
        InSequence sequence;
        EXPECT_CALL(*ready_condition_, handleTermination(_, 0));
        EXPECT_CALL(*ready_condition_, wait(_, _, _))
            .WillOnce(Invoke([](cpp::stop_token token, const Handle&, std::chrono::milliseconds) {
                EXPECT_FALSE(token.stop_requested());
                return Result<void>{};
            }));
    }
    Component& component = createComponent(selfTerminatingConfig());

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_TRUE(component.active());
}

TEST_F(ComponentTest, TerminationDuringStartWaitsUntilComponentIsStarting)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "Given an inactive component. "
        "When a termination is reported from another thread right after the resource was started and tracked. "
        "Then the termination waits until activation released the state, is ignored, and the activation fails.");

    // The failed activation cleans up the process, which has already terminated.
    expectStopOfDeadProcess(*stop_action_);
    Component& component = createComponent();

    std::atomic_bool termination_handled{false};
    std::thread termination_thread;

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(Invoke([&](cpp::stop_token, IComponent&) {
        // Like the OsHandler thread reporting the termination right after the insertion.
        termination_thread = std::thread([&component, &termination_handled]() {
            EXPECT_EQ(component.tryHandleTermination(mock_handle, 1), TerminationResult::kIgnore);
            termination_handled.store(true);
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(10));

        // The state is still locked by activate().
        EXPECT_FALSE(termination_handled.load());
        return Result<StartedResource>{StartedResource{mock_handle}};
    }));
    EXPECT_CALL(*ready_condition_, wait(_, _, _))
        .WillOnce(Invoke([&](cpp::stop_token token, const Handle&, std::chrono::milliseconds) {
            termination_thread.join();

            EXPECT_TRUE(termination_handled.load());
            EXPECT_FALSE(token.stop_requested());
            return Result<void>{};
        }));

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kFailure);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, DeactivateInTerminatedStateSucceeds)
{
    RecordProperty(
        "Description",
        "Given an inactive component. "
        "When it is deactivated. "
        "Then deactivation succeeds without calling the stop action.");

    Component& component = createComponent();

    EXPECT_EQ(component.deactivate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, DeactivateWithEmptyHandleIsInactiveImmediately)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Given an active component whose start action returned an empty handle. "
        "When the component is deactivated. "
        "Then deactivation succeeds and the component is not active without waiting for a termination.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsEmptyHandle);
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Return(RequestResult::kSuccess));
    Component& component = createComponent();

    static_cast<void>(component.activate(cpp::stop_token{}));
    const auto result = component.deactivate(cpp::stop_token{});

    EXPECT_EQ(result, RequestResult::kSuccess);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, CanActivateAgainAfterDeactivateWithEmptyHandle)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Given a component whose start action returns an empty handle, which has been activated and deactivated. "
        "When the component is activated again. "
        "Then activation succeeds and the component is active.");

    // Without a resource there is no termination to wait for, so the component
    // goes straight back to the terminated state and can be activated again.
    EXPECT_CALL(*start_action_, start(_, _)).Times(2).WillRepeatedly(kStartsEmptyHandle);
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Return(RequestResult::kSuccess));
    Component& component = createComponent();

    static_cast<void>(component.activate(cpp::stop_token{}));
    static_cast<void>(component.deactivate(cpp::stop_token{}));
    const auto result = component.activate(cpp::stop_token{});

    EXPECT_EQ(result, RequestResult::kSuccess);
    EXPECT_TRUE(component.active());
}

TEST_F(ComponentTest, CanActivateAgainAfterSelfTerminatingProcessExitedBeforeTrackingAndWasDeactivated)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "Given an active self-terminating component whose process exited with status 0 before it was tracked. "
        "When the component is deactivated and activated again. "
        "Then deactivation makes the component inactive immediately, since the termination was already handled, and "
        "the second activation succeeds.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(startsAlreadyExitedProcess(0)).WillOnce(kStartsProcess);
    // The stop action succeeds for the invalidated handle without anything left to terminate.
    expectStopOfDeadProcess(*stop_action_);
    Component& component = createComponent(selfTerminatingConfig());

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);

    EXPECT_EQ(component.deactivate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_FALSE(component.active());

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_TRUE(component.active());
}

TEST_F(ComponentTest, DeactivateOfRunningProcessWaitsForTermination)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Given an active component whose process is still running. "
        "When the component is deactivated. "
        "Then deactivation only returns once the termination is reported, without stopping the process "
        "forcefully, and the component can be activated again afterwards.");

    EXPECT_CALL(*start_action_, start(_, _)).Times(2).WillRepeatedly(kStartsProcess);
    Component& component = createComponent();

    std::atomic_bool termination_reported{false};
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Invoke([&](cpp::stop_token, const Handle&) {
        termination_thread_ = cpp::jthread{[&] {
            termination_reported.store(true);
            EXPECT_EQ(component.tryHandleTermination(mock_handle, 0), TerminationResult::kIgnore);
        }};
        return Result<RequestResult>{RequestResult::kSuccess};
    }));

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    ASSERT_EQ(component.deactivate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_TRUE(termination_reported.load());
    EXPECT_FALSE(component.active());

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
}

TEST_F(ComponentTest, DeactivateForcesStopAfterShutdownTimeout)
{
    RecordProperty(
        "Description",
        "Given an active component whose process ignores the stop request. "
        "When the component is deactivated and the shutdown timeout expires. "
        "Then the process is stopped forcefully, and deactivation succeeds once it terminated.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Return(RequestResult::kSuccess));
    EXPECT_CALL(*force_stop_action_, forceStop(_, _))
        .WillOnce(DoAll(WithArg<1>(Invoke(expect_mock_handle)), Invoke(reportTerminationLater())));
    Component& component = createComponent(configWithShutdownTimeout(std::chrono::milliseconds{0}));

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_EQ(component.deactivate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, DeactivateFailsWhenProcessDoesNotTerminate)
{
    RecordProperty(
        "Description",
        "Given an active component whose process does not terminate, not even when stopped forcefully. "
        "When the component is deactivated. "
        "Then deactivation fails after a bounded wait, the component is inactive and can be activated again, and a "
        "late termination is ignored.");

    EXPECT_CALL(*start_action_, start(_, _)).Times(2).WillRepeatedly(kStartsProcess);
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Return(RequestResult::kSuccess));
    EXPECT_CALL(*force_stop_action_, forceStop(_, _)).WillOnce(Return(RequestResult::kSuccess));
    Component& component = createComponent(configWithShutdownTimeout(std::chrono::milliseconds{0}));

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_EQ(component.deactivate(cpp::stop_token{}), RequestResult::kFailure);
    EXPECT_FALSE(component.active());

    EXPECT_EQ(terminateFromOtherThread(component, 0), TerminationResult::kIgnore);
    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
}

TEST_F(ComponentTest, DeactivateSucceedsWhenSigtermFailsForAlreadyTerminatedProcess)
{
    RecordProperty(
        "Description",
        "Given an active component whose process has already terminated, but whose termination is not handled yet. "
        "When it is deactivated and the stop action fails because of that. "
        "Then the termination is still waited for, the process is not stopped forcefully, deactivation succeeds and "
        "the component is inactive.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Invoke(reportTerminationLater(RequestResult::kFailure)));
    Component& component = createComponent();

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_EQ(component.deactivate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, DeactivateFailsWhenSigtermCannotBeSent)
{
    RecordProperty(
        "Description",
        "Given an active component. "
        "When it is deactivated, the stop action fails and no termination is reported. "
        "Then the process is not stopped forcefully, deactivation fails after a bounded wait and the component is "
        "inactive.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Return(RequestResult::kFailure));
    Component& component = createComponent();

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_EQ(component.deactivate(cpp::stop_token{}), RequestResult::kFailure);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, DeactivateSucceedsWhenSigkillFailsForAlreadyTerminatedProcess)
{
    RecordProperty(
        "Description",
        "Given an active component whose process ignores the stop request. "
        "When it is deactivated and the force stop action fails after the shutdown timeout, because the process "
        "has terminated in the meantime. "
        "Then the termination is still waited for, deactivation succeeds and the component is inactive.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Return(RequestResult::kSuccess));
    EXPECT_CALL(*force_stop_action_, forceStop(_, _)).WillOnce(Invoke(reportTerminationLater(RequestResult::kFailure)));
    Component& component = createComponent(configWithShutdownTimeout(std::chrono::milliseconds{0}));

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_EQ(component.deactivate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, DeactivateFailsWhenSigkillCannotBeSent)
{
    RecordProperty(
        "Description",
        "Given an active component whose process ignores the stop request. "
        "When it is deactivated, the force stop action fails after the shutdown timeout and no termination is "
        "reported. "
        "Then deactivation fails after a bounded wait and the component is inactive.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Return(RequestResult::kSuccess));
    EXPECT_CALL(*force_stop_action_, forceStop(_, _)).WillOnce(Return(RequestResult::kFailure));
    Component& component = createComponent(configWithShutdownTimeout(std::chrono::milliseconds{0}));

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_EQ(component.deactivate(cpp::stop_token{}), RequestResult::kFailure);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, DeactivateWithEmptyHandleSucceedsWhenStopActionFails)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "Given an active component whose start action returned an empty handle. "
        "When the component is deactivated and the stop action fails. "
        "Then deactivation succeeds, because nothing is left running, and the component is not active.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsEmptyHandle);
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Return(RequestResult::kFailure));
    Component& component = createComponent();

    static_cast<void>(component.activate(cpp::stop_token{}));
    const auto result = component.deactivate(cpp::stop_token{});

    EXPECT_EQ(result, RequestResult::kSuccess);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, CanActivateAgainAfterUnexpectedTermination)
{
    RecordProperty(
        "Description",
        "Given an active component whose process terminated unexpectedly. "
        "When the component is activated again. "
        "Then activation succeeds, there is no fault state.");

    EXPECT_CALL(*start_action_, start(_, _)).Times(2).WillRepeatedly(kStartsProcess);
    Component& component = createComponent();

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    ASSERT_EQ(terminateFromOtherThread(component, 1), TerminationResult::kFailure);
    EXPECT_FALSE(component.active());

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_TRUE(component.active());
}

TEST_F(ComponentTest, DeactivateAfterUnexpectedTerminationSucceeds)
{
    RecordProperty(
        "Description",
        "Given an active component whose process terminated unexpectedly. "
        "When the component is deactivated. "
        "Then deactivation succeeds without calling the stop action, the component already cleaned up.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    Component& component = createComponent();

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    ASSERT_EQ(terminateFromOtherThread(component, 1), TerminationResult::kFailure);

    EXPECT_EQ(component.deactivate(cpp::stop_token{}), RequestResult::kSuccess);
}

TEST_F(ComponentTest, SelfTerminatingExitZeroInReadyStateIsIgnored)
{
    RecordProperty(
        "Description",
        "Given an active self-terminating component. "
        "When its process exits with status 0. "
        "Then the termination is ignored and the component stays active.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    Component& component = createComponent(selfTerminatingConfig());

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);

    EXPECT_EQ(terminateFromOtherThread(component, 0), TerminationResult::kIgnore);
    EXPECT_TRUE(component.active());
}

TEST_F(ComponentTest, SelfTerminatingExitNonZeroInReadyStateIsFailure)
{
    RecordProperty(
        "Description",
        "Given an active self-terminating component. "
        "When its process exits with a non-zero status. "
        "Then the termination is reported as a failure and the component is not active.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    Component& component = createComponent(selfTerminatingConfig());

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);

    EXPECT_EQ(terminateFromOtherThread(component, 1), TerminationResult::kFailure);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, SelfTerminatingExitZeroInStartingStateIsIgnored)
{
    RecordProperty(
        "Description",
        "Given a self-terminating component waiting for its ready condition. "
        "When its process exits with status 0 and the ready condition is met. "
        "Then the termination is ignored, activation succeeds and the component is active.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*ready_condition_, wait(_, _, _)).WillOnce(terminateWhileWaiting(0));
    Component& component = createComponent(selfTerminatingConfig());

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_TRUE(component.active());
}

TEST_F(ComponentTest, SelfTerminatingExitNonZeroInStartingStateFailsActivation)
{
    RecordProperty(
        "Description",
        "Given a self-terminating component waiting for its ready condition. "
        "When its process exits with a non-zero status. "
        "Then the termination is ignored, the activation fails and the component is not active.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    // The failed activation cleans up the process, which has already terminated.
    expectStopOfDeadProcess(*stop_action_);
    EXPECT_CALL(*ready_condition_, wait(_, _, _)).WillOnce(terminateWhileWaiting(1));
    Component& component = createComponent(selfTerminatingConfig());

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kFailure);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, StopTokenInterruptsWaitForReadyCondition)
{
    RecordProperty(
        "Description",
        "Given a component waiting for its ready condition. "
        "When a stop is requested on the token passed to activate. "
        "Then the ready condition is interrupted, activation fails and the process is stopped.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    Component& component = createComponent();

    cpp::stop_source stop_source;
    EXPECT_CALL(*ready_condition_, wait(_, _, _))
        .WillOnce(Invoke([&stop_source](cpp::stop_token token, const Handle&, std::chrono::milliseconds) {
            EXPECT_FALSE(token.stop_requested());
            static_cast<void>(stop_source.request_stop());
            EXPECT_TRUE(token.stop_requested());
            return notReady();
        }));

    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Invoke([this](cpp::stop_token token, const Handle& handle) {
        // Stopping cannot be interrupted.
        EXPECT_FALSE(token.stop_requested());
        return reportTerminationLater()(token, handle);
    }));

    EXPECT_EQ(component.activate(stop_source.get_token()), RequestResult::kFailure);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, ReadyConditionMetDespiteStopRequestActivatesComponent)
{
    RecordProperty(
        "Description",
        "Given a component whose activation token is already stopped. "
        "When the ready condition is met anyway. "
        "Then activation succeeds, the token only interrupts the wait.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*ready_condition_, wait(_, _, _)).WillOnce(kReady);
    Component& component = createComponent();

    cpp::stop_source stop_source;
    static_cast<void>(stop_source.request_stop());

    EXPECT_EQ(component.activate(stop_source.get_token()), RequestResult::kSuccess);
    EXPECT_TRUE(component.active());
}

TEST_F(ComponentTest, StoppedTokenDoesNotInterruptDeactivation)
{
    RecordProperty(
        "Description",
        "Given an active component. "
        "When it is deactivated with a stopped token. "
        "Then the token is not passed on to the stop action and the termination is still waited for.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Invoke([this](cpp::stop_token token, const Handle& handle) {
        EXPECT_FALSE(token.stop_requested());
        return reportTerminationLater()(token, handle);
    }));
    Component& component = createComponent();

    cpp::stop_source stop_source;
    static_cast<void>(stop_source.request_stop());

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_EQ(component.deactivate(stop_source.get_token()), RequestResult::kSuccess);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, FailedActivationStopsProcessAndAllowsReactivation)
{
    RecordProperty(
        "Description",
        "Given a component whose ready condition times out. "
        "When it is activated. "
        "Then the process is stopped and its termination waited for before activate returns, and the component "
        "can be activated again.");

    EXPECT_CALL(*start_action_, start(_, _)).Times(2).WillRepeatedly(kStartsProcess);
    EXPECT_CALL(*ready_condition_, wait(_, _, _)).WillOnce(readyTimesOut()).WillOnce(kReady);
    EXPECT_CALL(*stop_action_, stop(_, _))
        .WillOnce(DoAll(WithArg<1>(Invoke(expect_mock_handle)), Invoke(reportTerminationLater())));
    Component& component = createComponent();

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kTimeout);
    EXPECT_FALSE(component.active());

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_TRUE(component.active());
}

TEST_F(ComponentTest, FailedActivationForcesStopAfterShutdownTimeout)
{
    RecordProperty(
        "Description",
        "Given a component whose activation failed and whose process ignores the stop request. "
        "When the shutdown timeout expires. "
        "Then the process is stopped forcefully and its termination waited for.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Return(RequestResult::kSuccess));
    EXPECT_CALL(*force_stop_action_, forceStop(_, _)).WillOnce(Invoke(reportTerminationLater()));
    EXPECT_CALL(*ready_condition_, wait(_, _, _)).WillOnce(readyFails());
    Component& component = createComponent(configWithShutdownTimeout(std::chrono::milliseconds{0}));

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kFailure);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, FailedActivationDoesNotStopForcefullyWhenStopActionFails)
{
    RecordProperty(
        "Description",
        "Given a component whose activation failed. "
        "When the stop action fails. "
        "Then the process is not stopped forcefully, and the component can be activated again.");

    EXPECT_CALL(*start_action_, start(_, _)).Times(2).WillRepeatedly(kStartsProcess);
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Return(RequestResult::kFailure));
    EXPECT_CALL(*ready_condition_, wait(_, _, _)).WillOnce(readyFails()).WillOnce(kReady);
    Component& component = createComponent();

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kFailure);
    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
}

TEST_F(ComponentTest, FailedActivationDoesNotWaitForeverForForcedStop)
{
    RecordProperty(
        "Description",
        "Given a component whose activation failed and whose process does not terminate, not even when stopped "
        "forcefully. "
        "When the activation cleans up. "
        "Then it gives up after a bounded wait, the component is inactive and a late termination is ignored.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Return(RequestResult::kSuccess));
    EXPECT_CALL(*force_stop_action_, forceStop(_, _)).WillOnce(Return(RequestResult::kSuccess));
    EXPECT_CALL(*ready_condition_, wait(_, _, _)).WillOnce(readyTimesOut());
    Component& component = createComponent(configWithShutdownTimeout(std::chrono::milliseconds{0}));

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kTimeout);
    EXPECT_FALSE(component.active());
    EXPECT_EQ(terminateFromOtherThread(component, 0), TerminationResult::kIgnore);
}

TEST_F(ComponentTest, FailedActivationIsRetriedUpToConfiguredAttempts)
{
    RecordProperty(
        "Description",
        "Given a component configured with 2 activation retries whose ready condition always times out. "
        "When it is activated. "
        "Then it is started 3 times, every attempt is cleaned up, the result of the last attempt is returned and "
        "the component is inactive.");

    EXPECT_CALL(*start_action_, start(_, _)).Times(3).WillRepeatedly(kStartsProcess);
    EXPECT_CALL(*ready_condition_, prepare()).Times(3);
    EXPECT_CALL(*ready_condition_, wait(_, _, _)).Times(3).WillRepeatedly(readyTimesOut());
    EXPECT_CALL(*stop_action_, stop(_, _)).Times(3).WillRepeatedly(Invoke(reportTerminationLater()));
    Component& component = createComponent(configWithRetries(2U));

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kTimeout);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, RetrySucceedsAfterFailedAttempt)
{
    RecordProperty(
        "Description",
        "Given a component configured with activation retries whose first attempt fails. "
        "When it is activated and the second attempt succeeds. "
        "Then the first process is stopped, activation succeeds and the component is active.");

    EXPECT_CALL(*start_action_, start(_, _)).Times(2).WillRepeatedly(kStartsProcess);
    EXPECT_CALL(*ready_condition_, wait(_, _, _)).WillOnce(readyFails()).WillOnce(kReady);
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Invoke(reportTerminationLater()));
    Component& component = createComponent(configWithRetries(3U));

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_TRUE(component.active());
}

TEST_F(ComponentTest, UnexpectedTerminationDuringStartupIsRetried)
{
    RecordProperty(
        "Description",
        "Given a component configured with activation retries whose process crashes during startup. "
        "When it is activated and the process of the second attempt starts up. "
        "Then the crash is ignored, so that the graph does not abort, and activation succeeds.");

    EXPECT_CALL(*start_action_, start(_, _)).Times(2).WillRepeatedly(kStartsProcess);
    // The failed attempt cleans up the process, which has already terminated.
    expectStopOfDeadProcess(*stop_action_);
    EXPECT_CALL(*ready_condition_, wait(_, _, _)).WillOnce(terminateWhileWaiting(1, notReady())).WillOnce(kReady);
    Component& component = createComponent(configWithRetries(1U));

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_TRUE(component.active());
}

TEST_F(ComponentTest, CancelledActivationIsNotRetried)
{
    RecordProperty(
        "Description",
        "Given a component configured with activation retries. "
        "When its activation is cancelled while the first attempt waits for the ready condition. "
        "Then the process is stopped, no further attempt is made, activation fails and the component is inactive, "
        "so that it can be activated again.");

    EXPECT_CALL(*start_action_, start(_, _)).Times(2).WillRepeatedly(kStartsProcess);
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Invoke(reportTerminationLater()));

    cpp::stop_source stop_source;
    EXPECT_CALL(*ready_condition_, wait(_, _, _))
        .WillOnce(Invoke([&stop_source](cpp::stop_token, const Handle&, std::chrono::milliseconds) {
            static_cast<void>(stop_source.request_stop());
            return notReady();
        }))
        .WillOnce(kReady);
    Component& component = createComponent(configWithRetries(3U));

    EXPECT_EQ(component.activate(stop_source.get_token()), RequestResult::kFailure);
    EXPECT_FALSE(component.active());

    // The second start is the reactivation, not a retry.
    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
}

TEST_F(ComponentTest, StartFailureIsRetried)
{
    RecordProperty(
        "Description",
        "Given a component configured with activation retries. "
        "When starting its resource fails once. "
        "Then nothing is stopped, the start is retried and activation succeeds.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(startFails()).WillOnce(kStartsProcess);
    Component& component = createComponent(configWithRetries(1U));

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_TRUE(component.active());
}

TEST_F(ComponentTest, FailedCleanupIsNotRetried)
{
    RecordProperty(
        "Description",
        "Given a component configured with activation retries whose first attempt fails. "
        "When its process cannot be asked to stop. "
        "Then no further attempt is made, since it could start a second instance, and activation fails.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Return(RequestResult::kFailure));
    EXPECT_CALL(*ready_condition_, wait(_, _, _)).WillOnce(readyTimesOut());
    Component& component = createComponent(configWithRetries(3U));

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kTimeout);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, FailedCleanupOfAlreadyTerminatedProcessIsRetried)
{
    RecordProperty(
        "Description",
        "Given a component configured with activation retries whose first attempt fails. "
        "When its process cannot be asked to stop, because it has already terminated, and the termination is "
        "reported. "
        "Then the next attempt is made and activation succeeds.");

    EXPECT_CALL(*start_action_, start(_, _)).Times(2).WillRepeatedly(kStartsProcess);
    EXPECT_CALL(*ready_condition_, wait(_, _, _)).WillOnce(readyTimesOut()).WillOnce(kReady);
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Invoke(reportTerminationLater(RequestResult::kFailure)));
    Component& component = createComponent(configWithRetries(3U));

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_TRUE(component.active());
}

TEST_F(ComponentTest, SupervisionConstructedFromConfig)
{
    RecordProperty(
        "Description",
        "Given a supervised component configuration with a name, a uid and an alive supervision configuration. "
        "When the component is created. "
        "Then alive supervision is constructed from the name, the uid and the alive supervision configuration.");

    auto config = supervisedConfig();
    config->name = "comp";
    config->deployment_config.sandbox.uid = 1000U;
    config->component_properties.application_profile.alive_supervision->reporting_cycle_ms = 50U;

    EXPECT_CALL(
        factory_,
        constructSupervision(
            IdentifierHash{"comp"}, 1000U, Field(&configuration::ComponentAliveSupervision::reporting_cycle_ms, 50U)))
        .WillOnce(Return(ByMove(std::unique_ptr<IAliveSupervisionHandle>{})));

    createComponent(std::move(config));
}

TEST_F(ComponentTest, NoSupervisionConstructedWhenUnsupervised)
{
    RecordProperty(
        "Description",
        "Given an unsupervised component configuration. "
        "When the component is created. "
        "Then no alive supervision is constructed and no environment variable is added.");

    auto config = configWithShutdownTimeout(kNeverExpires);
    const auto* const config_ptr = config.get();
    config->component_properties.application_profile.application_type = configuration::ApplicationType::Reporting;

    EXPECT_CALL(factory_, constructSupervision(_, _, _)).Times(0);

    createComponent(std::move(config));

    EXPECT_EQ(config_ptr->deployment_config.environmental_variables.size(), 0U);
}

TEST_F(ComponentTest, AliveInterfacePathAddedToEnvironment)
{
    RecordProperty(
        "Description",
        "Given a supervised component configuration. "
        "When the component is created. "
        "Then the connection id of the alive supervision is added to the environment as LCM_ALIVE_INTERFACE_PATH.");

    auto config = supervisedConfig();
    const auto* const config_ptr = config.get();
    static_cast<void>(provideSupervision());

    createComponent(std::move(config));

    ASSERT_EQ(config_ptr->deployment_config.environmental_variables.size(), 1U);
    const auto& variable = *config_ptr->deployment_config.environmental_variables.begin();
    EXPECT_EQ(variable.key(), "LCM_ALIVE_INTERFACE_PATH");
    EXPECT_EQ(variable.value(), "/test_path");
}

TEST_F(ComponentTest, FailedSupervisionConstructionFailsActivation)
{
    RecordProperty(
        "Description",
        "Given a supervised component whose alive supervision could not be constructed. "
        "When it is activated. "
        "Then activation fails without starting anything, and no environment variable is added.");

    auto config = supervisedConfig();
    const auto* const config_ptr = config.get();
    ON_CALL(factory_, constructSupervision(_, _, _))
        .WillByDefault(Return(ByMove(std::unique_ptr<IAliveSupervisionHandle>{})));
    Component& component = createComponent(std::move(config));

    const auto result = component.activate(cpp::stop_token{});

    EXPECT_EQ(result, RequestResult::kFailure);
    EXPECT_EQ(config_ptr->deployment_config.environmental_variables.size(), 0U);
}

TEST_F(ComponentTest, SupervisionActivatedWhenReady)
{
    RecordProperty(
        "Description",
        "Given a supervised component. "
        "When it is activated and its ready condition is met. "
        "Then supervision is activated.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    auto* const supervision = provideSupervision();
    EXPECT_CALL(*supervision, activateSupervision(_)).WillOnce(Return(true));
    Component& component = createComponent(supervisedConfig());

    static_cast<void>(component.activate(cpp::stop_token{}));
}

TEST_F(ComponentTest, SupervisionNotActivatedWhenProcessTerminatedWhileWaitingForReadyCondition)
{
    RecordProperty(
        "Description",
        "Given a supervised, self-terminating component waiting for its ready condition. "
        "When its process exits with status 0 and the ready condition is met. "
        "Then activation succeeds without activating supervision for the terminated process.");

    auto* const supervision = provideSupervision();
    EXPECT_CALL(*supervision, activateSupervision(_)).Times(0);
    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*ready_condition_, wait(_, _, _)).WillOnce(terminateWhileWaiting(0));
    Component& component = createComponent(supervisedSelfTerminatingConfig());

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_TRUE(component.active());
}

TEST_F(ComponentTest, SupervisionNotActivatedWhenProcessTerminatedBeforeTracking)
{
    RecordProperty(
        "Description",
        "Given a supervised, self-terminating component whose process exits with status 0 before it is tracked. "
        "When the component is activated and its ready condition is met. "
        "Then activation succeeds without activating supervision for the terminated process.");

    auto* const supervision = provideSupervision();
    EXPECT_CALL(*supervision, activateSupervision(_)).Times(0);
    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(startsAlreadyExitedProcess(0));
    Component& component = createComponent(supervisedSelfTerminatingConfig());

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_TRUE(component.active());
}

TEST_F(ComponentTest, SupervisionActivationFailureStopsProcess)
{
    RecordProperty(
        "Description",
        "Given a supervised component whose ready condition is met. "
        "When supervision cannot be activated. "
        "Then activation fails and the process is stopped, so it never runs without supervision.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    auto* const supervision = provideSupervision();
    Component& component = createComponent(supervisedConfig());

    InSequence sequence;
    EXPECT_CALL(*supervision, activateSupervision(_)).WillOnce(Return(false));
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Invoke(reportTerminationLater()));

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kFailure);
    EXPECT_FALSE(component.active());
    EXPECT_EQ(component.deactivate(cpp::stop_token{}), RequestResult::kSuccess);
}

TEST_F(ComponentTest, SupervisionNotActivatedWhenStartFails)
{
    RecordProperty(
        "Description",
        "Given a supervised component. "
        "When it is activated and starting its process fails. "
        "Then supervision is not activated.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(startFails());
    auto* const supervision = provideSupervision();
    EXPECT_CALL(*supervision, activateSupervision(_)).Times(0);
    Component& component = createComponent(supervisedConfig());

    static_cast<void>(component.activate(cpp::stop_token{}));
}

TEST_F(ComponentTest, SupervisionDeactivatedImmediatelyOnTermination)
{
    RecordProperty(
        "Description",
        "Given an active supervised component. "
        "When its process terminates. "
        "Then supervision is deactivated right away, without waiting for a deactivation.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    auto* const supervision = provideSupervision();
    {
        InSequence sequence;
        EXPECT_CALL(*supervision, activateSupervision(_)).WillOnce(Return(true));
        EXPECT_CALL(*supervision, deactivateSupervision(_)).WillOnce(Return(true));
    }
    Component& component = createComponent(supervisedConfig());

    static_cast<void>(component.activate(cpp::stop_token{}));
    static_cast<void>(component.tryHandleTermination(mock_handle, 1));

    // deactivate() is never called because there is nothing reading the event queue
}

TEST_F(ComponentTest, SupervisionDeactivatedOnSuccessfulSelfTermination)
{
    RecordProperty(
        "Description",
        "Given an active supervised, self-terminating component. "
        "When its process terminates without failure. "
        "Then supervision is deactivated right away, while the component remains active.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    auto* const supervision = provideSupervision();
    {
        InSequence sequence;
        EXPECT_CALL(*supervision, activateSupervision(_)).WillOnce(Return(true));
        EXPECT_CALL(*supervision, deactivateSupervision(_)).WillOnce(Return(true));
    }
    Component& component = createComponent(supervisedSelfTerminatingConfig());

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_EQ(terminateFromOtherThread(component, 0), TerminationResult::kIgnore);
    EXPECT_TRUE(component.active());
}

TEST_F(ComponentTest, SupervisionDeactivatedBeforeStopAction)
{
    RecordProperty(
        "Description",
        "Given an active supervised component. "
        "When it is deactivated. "
        "Then supervision is deactivated before the process is asked to stop.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    auto* const supervision = provideSupervision();
    Component& component = createComponent(supervisedConfig());

    static_cast<void>(component.activate(cpp::stop_token{}));

    InSequence sequence;
    EXPECT_CALL(*supervision, deactivateSupervision(_)).WillOnce(Return(true));
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Invoke(reportTerminationLater()));

    static_cast<void>(component.deactivate(cpp::stop_token{}));
}

TEST_F(ComponentTest, SupervisionDeactivationFailureIsIgnoredOnDeactivate)
{
    RecordProperty(
        "Description",
        "Given an active supervised component. "
        "When it is deactivated and supervision cannot be deactivated. "
        "Then the process is stopped anyway and deactivation succeeds.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    auto* const supervision = provideSupervision();
    EXPECT_CALL(*supervision, activateSupervision(_)).WillOnce(Return(true));
    Component& component = createComponent(supervisedConfig());

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);

    EXPECT_CALL(*supervision, deactivateSupervision(_)).WillOnce(Return(false));
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Invoke(reportTerminationLater()));

    EXPECT_EQ(component.deactivate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, SupervisionDeactivationFailureIsIgnoredOnTermination)
{
    RecordProperty(
        "Description",
        "Given an active supervised component. "
        "When its process terminates unexpectedly and supervision cannot be deactivated. "
        "Then the termination is a failure, the component is inactive and can be activated again.");

    EXPECT_CALL(*start_action_, start(_, _)).Times(2).WillRepeatedly(kStartsProcess);
    auto* const supervision = provideSupervision();
    EXPECT_CALL(*supervision, deactivateSupervision(_)).WillOnce(Return(false));
    Component& component = createComponent(supervisedConfig());

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_EQ(terminateFromOtherThread(component, 1), TerminationResult::kFailure);
    EXPECT_FALSE(component.active());

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
}

TEST_F(ComponentTest, SupervisionFailureWhileReadyStopsProcessForcefully)
{
    RecordProperty(
        "Description",
        "Given an active supervised component. "
        "When a supervision failure is reported which happened after supervision was activated. "
        "Then the process is stopped forcefully.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*force_stop_action_, forceStop(_, _))
        .WillOnce(DoAll(WithArg<1>(Invoke(expect_mock_handle)), Return(RequestResult::kSuccess)));
    static_cast<void>(provideSupervision());
    Component& component = createComponent(supervisedConfig());

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    component.handleSupervisionFailure(std::chrono::nanoseconds::max());
}

TEST_F(ComponentTest, SupervisionFailureFromBeforeActivationIsIgnored)
{
    RecordProperty(
        "Description",
        "Given an active supervised component. "
        "When a supervision failure is reported which happened before supervision was activated. "
        "Then it is ignored.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    static_cast<void>(provideSupervision());
    Component& component = createComponent(supervisedConfig());

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    component.handleSupervisionFailure(std::chrono::nanoseconds{0});
}

TEST_F(ComponentTest, SupervisionFailureWhileNotReadyIsIgnored)
{
    RecordProperty(
        "Description",
        "Given a supervised component waiting for its ready condition. "
        "When a supervision failure is reported. "
        "Then it is ignored, a starting component is not supervised yet.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    static_cast<void>(provideSupervision());
    Component& component = createComponent(supervisedConfig());

    EXPECT_CALL(*ready_condition_, wait(_, _, _))
        .WillOnce(Invoke([&component](cpp::stop_token, const Handle&, std::chrono::milliseconds) {
            component.handleSupervisionFailure(std::chrono::nanoseconds::max());
            return Result<void>{};
        }));

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
}

TEST_F(ComponentTest, SupervisionFailureAfterTerminationIsIgnored)
{
    RecordProperty(
        "Description",
        "Given an active supervised self-terminating component whose process exited with 0. "
        "When a supervision failure is reported. "
        "Then it is ignored, since there is no process left to stop.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    static_cast<void>(provideSupervision());
    Component& component = createComponent(supervisedSelfTerminatingConfig());

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    ASSERT_EQ(terminateFromOtherThread(component, 0), TerminationResult::kIgnore);
    ASSERT_TRUE(component.active());

    component.handleSupervisionFailure(std::chrono::nanoseconds::max());
}

TEST_F(ComponentTest, ForceStopStopsRunningProcess)
{
    RecordProperty(
        "Description",
        "Given an active component. "
        "When forceStop is called. "
        "Then the process is stopped forcefully.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*force_stop_action_, forceStop(_, _))
        .WillOnce(DoAll(WithArg<1>(Invoke(expect_mock_handle)), Return(RequestResult::kSuccess)));
    Component& component = createComponent();

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    component.forceStop();
}

TEST_F(ComponentTest, ForceStopStopsStartingProcess)
{
    RecordProperty(
        "Description",
        "Given a component waiting for its ready condition. "
        "When forceStop is called. "
        "Then the process is stopped forcefully.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess);
    EXPECT_CALL(*force_stop_action_, forceStop(_, _)).WillOnce(Return(RequestResult::kSuccess));
    Component& component = createComponent();

    EXPECT_CALL(*ready_condition_, wait(_, _, _))
        .WillOnce(Invoke([&component](cpp::stop_token, const Handle&, std::chrono::milliseconds) {
            component.forceStop();
            return Result<void>{};
        }));

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
}

TEST_F(ComponentTest, ForceStopDoesNothingWithoutRunningProcess)
{
    RecordProperty(
        "Description",
        "Given an inactive component, and an active component without a resource. "
        "When forceStop is called. "
        "Then the force stop action is not called.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsEmptyHandle);
    Component& component = createComponent();

    component.forceStop();

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    component.forceStop();
}

/// @brief One case of a component with a ProcessTerminatedReadyCondition whose process exits during activation.
struct ProcessTerminatedCase
{
    /// @brief Name of the test case.
    const char* name;
    bool is_self_terminating;
    int32_t exit_status;
    RequestResult expected_activation;
};

class ComponentProcessTerminatedReadyConditionTest : public TestWithParam<ProcessTerminatedCase>
{
};

TEST_P(ComponentProcessTerminatedReadyConditionTest, TerminationDuringActivationDecidesActivation)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Given a component with a ProcessTerminatedReadyCondition. "
        "When its process exits during activation. "
        "Then the termination is ignored, so that only the activation reports the outcome, and activation only "
        "succeeds for a self-terminating component exiting with status 0. A failed activation returns kFailure "
        "rather than kTimeout, which shows that the wait ended because of the termination.");

    const ProcessTerminatedCase& param = GetParam();

    NiceMock<MockSupervisionFactory> factory;

    std::promise<void> started;
    auto started_future = started.get_future();

    auto start_action = std::make_unique<MockStartAction>();
    EXPECT_CALL(*start_action, start(_, _)).WillOnce(Invoke([&started](cpp::stop_token, IComponent&) {
        started.set_value();
        return Result<StartedResource>{StartedResource{mock_handle}};
    }));

    auto config = configWithShutdownTimeout(kNeverExpires);
    config->component_properties.application_profile.is_self_terminating = param.is_self_terminating;

    // Only a failed activation stops the process, which has already terminated then.
    Component component(
        std::move(start_action),
        std::make_unique<NiceMock<MockStopAction>>(),
        std::make_unique<StrictMock<MockForceStopAction>>(),
        std::make_unique<ProcessTerminatedReadyCondition>(),
        factory,
        std::move(config));

    auto activation = std::async(std::launch::async, [&component] {
        return component.activate(cpp::stop_token{});
    });

    started_future.wait();
    const TerminationResult termination_result = terminateFromOtherThread(component, param.exit_status);

    EXPECT_EQ(activation.get(), param.expected_activation);
    EXPECT_EQ(termination_result, TerminationResult::kIgnore);
}

INSTANTIATE_TEST_SUITE_P(
    ComponentTest,
    ComponentProcessTerminatedReadyConditionTest,
    Values(
        ProcessTerminatedCase{"SucceedsOnExitZero", true, 0, RequestResult::kSuccess},
        ProcessTerminatedCase{"FailsOnNonZeroExit", true, 1, RequestResult::kFailure},
        ProcessTerminatedCase{"FailsWhenNotSelfTerminating", false, 0, RequestResult::kFailure}),
    [](const TestParamInfo<ProcessTerminatedCase>& param_info) {
        return std::string{param_info.param.name};
    });

TEST_F(ComponentTest, SelfTerminatingExitWhileStartingDoesNotBlockReactivation)
{
    RecordProperty(
        "Description",
        "Given a self-terminating component whose process exits with 0 while starting. "
        "When the component is deactivated. "
        "Then the component is terminated immediately and can be activated again.");

    EXPECT_CALL(*start_action_, start(_, _)).Times(2).WillRepeatedly(kStartsProcess);
    expectStopOfDeadProcess(*stop_action_);
    EXPECT_CALL(*ready_condition_, wait(_, _, _)).WillOnce(terminateWhileWaiting(0)).WillOnce(kReady);
    Component& component = createComponent(selfTerminatingConfig());

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_EQ(component.deactivate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_FALSE(component.active());

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
}

TEST_F(ComponentTest, SelfTerminatingExitWhileReadyDoesNotBlockReactivation)
{
    RecordProperty(
        "Description",
        "Given a self-terminating component whose process exits with 0 after it became ready. "
        "When the component is deactivated. "
        "Then the component is terminated immediately and can be activated again.");

    EXPECT_CALL(*start_action_, start(_, _)).Times(2).WillRepeatedly(kStartsProcess);
    expectStopOfDeadProcess(*stop_action_);
    EXPECT_CALL(*ready_condition_, wait(_, _, _)).Times(2).WillRepeatedly(kReady);
    Component& component = createComponent(selfTerminatingConfig());

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_EQ(terminateFromOtherThread(component, 0), TerminationResult::kIgnore);

    EXPECT_EQ(component.deactivate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_FALSE(component.active());

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
}

TEST_F(ComponentTest, LateTerminationOfPreviousInstanceIsIgnoredWhileReady)
{
    RecordProperty(
        "Description",
        "Given a component whose process did not terminate after being stopped forcefully, and which was activated "
        "again with a new process. "
        "When the termination of the previous process is reported late. "
        "Then it is ignored and the component stays active, while a termination of the new process is a failure.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess).WillOnce(kRestartsProcess);
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Return(RequestResult::kSuccess));
    // The forced stop reaches the process, but it does not terminate in time.
    EXPECT_CALL(*force_stop_action_, forceStop(_, _)).WillOnce(Return(RequestResult::kSuccess));
    Component& component = createComponent(configWithShutdownTimeout(std::chrono::milliseconds{0}));

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    ASSERT_EQ(component.deactivate(cpp::stop_token{}), RequestResult::kFailure);
    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);

    EXPECT_EQ(terminateFromOtherThread(component, 1, mock_handle), TerminationResult::kIgnore);
    EXPECT_TRUE(component.active());

    EXPECT_EQ(terminateFromOtherThread(component, 1, restarted_handle), TerminationResult::kFailure);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, LateTerminationOfPreviousInstanceDoesNotCompleteDeactivation)
{
    RecordProperty(
        "Description",
        "Given a component which gave up on its previous process, and which was activated again with a new process. "
        "When the new process is deactivated and the termination of the previous process is reported meanwhile. "
        "Then the component keeps waiting for the termination of the new process.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess).WillOnce(kRestartsProcess);
    Component& component = createComponent();

    cpp::jthread late_termination_thread;

    // The previous process cannot be asked to stop, so the component gives up on it.
    EXPECT_CALL(*stop_action_, stop(_, _))
        .WillOnce(Return(RequestResult::kFailure))
        .WillOnce(Invoke([&component, &late_termination_thread](cpp::stop_token, const Handle& handle) {
            EXPECT_TRUE(isSameResource(handle, restarted_handle));
            late_termination_thread = cpp::jthread{[&component] {
                EXPECT_EQ(component.tryHandleTermination(mock_handle, 0), TerminationResult::kIgnore);
                // Only a component which still waits for the termination stops its resource forcefully.
                component.forceStop();
            }};
            return Result<RequestResult>{RequestResult::kSuccess};
        }));

    EXPECT_CALL(*force_stop_action_, forceStop(_, Truly([](const Handle& handle) {
                                                   return isSameResource(handle, restarted_handle);
                                               })))
        .WillOnce(Invoke(reportTerminationLater()));

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    ASSERT_EQ(component.deactivate(cpp::stop_token{}), RequestResult::kFailure);
    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);

    EXPECT_EQ(component.deactivate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_FALSE(component.active());
}

TEST_F(ComponentTest, LateTerminationOfPreviousInstanceIsIgnoredWhileStarting)
{
    RecordProperty(
        "Description",
        "Given a component which gave up on its previous process, and which is activated again with a new process. "
        "When the termination of the previous process is reported while waiting for the ready condition. "
        "Then it is not reported to the ready condition and the activation succeeds.");

    EXPECT_CALL(*start_action_, start(_, _)).WillOnce(kStartsProcess).WillOnce(kRestartsProcess);
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Return(RequestResult::kFailure));
    EXPECT_CALL(*ready_condition_, handleTermination(_, _)).Times(0);
    EXPECT_CALL(*ready_condition_, wait(_, _, _)).WillOnce(kReady).WillOnce(terminateWhileWaiting(1, {}, mock_handle));
    Component& component = createComponent();

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    ASSERT_EQ(component.deactivate(cpp::stop_token{}), RequestResult::kFailure);

    EXPECT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_TRUE(component.active());
}

TEST_F(ComponentTest, RecoveryActionIsTakenFromConfiguration)
{
    RecordProperty(
        "Description",
        "Given a component configured with a restart recovery action. "
        "When its recovery action is queried. "
        "Then the configured action is returned.");

    auto config = std::make_shared<configuration::ComponentConfig>();
    config->deployment_config.recovery_action = configuration::RestartAction{};
    const Component& component = createComponent(std::move(config));

    const auto& recovery_action = component.getRecoveryAction();
    ASSERT_TRUE(recovery_action.has_value());
    EXPECT_TRUE(std::holds_alternative<configuration::RestartAction>(*recovery_action));
}

TEST_F(ComponentTest, RecoveryActionIsEmptyIfNotConfigured)
{
    RecordProperty(
        "Description",
        "Given a component without a configured recovery action. "
        "When its recovery action is queried. "
        "Then no action is returned.");

    const Component& component = createComponent(std::make_shared<configuration::ComponentConfig>());

    EXPECT_FALSE(component.getRecoveryAction().has_value());
}

/// @brief Configuration with a restart recovery action which retries a failed activation once.
std::shared_ptr<configuration::ComponentConfig> configWithRestartAction()
{
    auto config = configWithRetries(1U);
    config->deployment_config.recovery_action = configuration::RestartAction{};
    return config;
}

TEST_F(ComponentTest, RecoverRestartsComponentWithActivationRetries)
{
    RecordProperty(
        "Description",
        "Given an active component with a restart recovery action and activation retries whose process terminated "
        "unexpectedly. "
        "When it is recovered and the first restart attempt fails. "
        "Then the attempt is retried like during an activation, recovery succeeds and the component is active.");

    EXPECT_CALL(*start_action_, start(_, _))
        .WillOnce(kStartsProcess)
        .WillOnce(kRestartsProcess)
        .WillOnce(kRestartsProcess);
    EXPECT_CALL(*ready_condition_, wait(_, _, _))
        .WillOnce(Return(Result<void>{}))
        .WillOnce(Return(Result<void>{MakeUnexpected(ExecErrc::kGeneralError)}))
        .WillOnce(Return(Result<void>{}));
    EXPECT_CALL(*stop_action_, stop(_, _)).WillOnce(Invoke(reportTerminationLater()));
    Component& component = createComponent(configWithRestartAction());

    ASSERT_EQ(component.activate(cpp::stop_token{}), RequestResult::kSuccess);
    ASSERT_EQ(terminateFromOtherThread(component, 1), TerminationResult::kFailure);
    ASSERT_FALSE(component.active());

    EXPECT_EQ(component.recover(cpp::stop_token{}), RequestResult::kSuccess);
    EXPECT_TRUE(component.active());
}

/// @brief Recovery actions with which the component cannot recover itself.
class ComponentRecoverWithoutRestartActionTest : public TestWithParam<std::optional<configuration::RecoveryAction>>
{
};

TEST_P(ComponentRecoverWithoutRestartActionTest, RecoverFailsWithoutStarting)
{
    RecordProperty(
        "Description",
        "Given a component with a switch Run Target recovery action or without any recovery action. "
        "When it is recovered. "
        "Then recovery fails, the process is not started and the component stays inactive.");

    NiceMock<MockSupervisionFactory> factory;
    auto config = configWithShutdownTimeout(kNeverExpires);
    config->deployment_config.recovery_action = GetParam();

    Component component(
        std::make_unique<StrictMock<MockStartAction>>(),
        std::make_unique<StrictMock<MockStopAction>>(),
        std::make_unique<StrictMock<MockForceStopAction>>(),
        std::make_unique<StrictMock<MockReadyCondition>>(),
        factory,
        std::move(config));

    EXPECT_EQ(component.recover(cpp::stop_token{}), IComponent::RequestResult::kFailure);
    EXPECT_FALSE(component.active());
}

INSTANTIATE_TEST_SUITE_P(
    RecoveryActions,
    ComponentRecoverWithoutRestartActionTest,
    Values(
        std::optional<configuration::RecoveryAction>{},
        std::optional<configuration::RecoveryAction>{configuration::SwitchRunTargetAction{"fallback"}}));

}  // namespace
}  // namespace score::mw::lifecycle::internal
