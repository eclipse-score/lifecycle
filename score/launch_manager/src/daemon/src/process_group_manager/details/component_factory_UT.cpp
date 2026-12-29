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
#include "score/mw/launch_manager/osal/mock_ifile_waiter.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component_factory.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/mock_iprocess.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/mock_safe_process_map_inserter.hpp"
#include "score/mw/lifecycle/execution_error.h"
#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <array>
#include <cstddef>
#include <thread>
#include <variant>

namespace score::mw::lifecycle::internal
{
namespace
{

using namespace ::testing;
using namespace std::chrono_literals;

constexpr osal::ProcessID kPid = 42;
constexpr std::uint32_t kReadyTimeoutMs = 1234U;

/// @brief A shutdown timeout which never expires during a test run, so that the termination reported
///        from another thread is always waited for, and a forced stop never happens by accident.
constexpr std::uint32_t kNeverExpiresMs = 3600U * 1000U;

alignas(osal::IpcCommsSync) std::array<std::byte, sizeof(osal::IpcCommsSync)> sync_buffer;

// The semaphores are never touched, since the launcher is mocked.
const osal::IpcCommsP mock_sync{reinterpret_cast<osal::IpcCommsSync*>(sync_buffer.data()), [](osal::IpcCommsSync*) {
                                }};

/// @brief Configuration of a component which runs a process.
std::shared_ptr<configuration::ComponentConfig> makeConfig(const configuration::ReadyCondition ready_condition)
{
    auto config = std::make_shared<configuration::ComponentConfig>();
    config->name = "test_component";
    config->component_properties.ready_condition = ready_condition;
    config->deployment_config.ready_timeout_ms = kReadyTimeoutMs;
    configuration::ProcessConfig process{};
    process.shutdown_timeout_ms = kNeverExpiresMs;
    process.sandbox.uid = 1000U;
    config->process = std::move(process);
    return config;
}

/// @brief Configuration of a component which runs no process.
std::shared_ptr<configuration::ComponentConfig> makeConfigWithoutProcess(
    const configuration::ReadyCondition ready_condition)
{
    auto config = std::make_shared<configuration::ComponentConfig>();
    config->name = "test_component";
    config->component_properties.ready_condition = ready_condition;
    config->deployment_config.ready_timeout_ms = kReadyTimeoutMs;
    return config;
}

class ComponentFactoryTest : public Test
{
  protected:
    ComponentFactoryTest()
    {
        // Started processes are still running when they are tracked, unless a test says otherwise.
        ON_CALL(process_map_, insertIfNotTerminated(_, _))
            .WillByDefault(Return(SafeProcessMapInsertResult{SafeProcessMapReturnType::kInserted}));
    }

    /// @brief Expect the component's process to be started, and return the given sync object.
    void expectProcessStarted(const osal::IpcCommsP& sync)
    {
        EXPECT_CALL(launcher_, startProcess(_, _, _))
            .WillOnce(DoAll(SetArgReferee<0>(kPid), SetArgReferee<1>(sync), Return(osal::OsalReturnType::kSuccess)));
    }

    ~ComponentFactoryTest() override
    {
        if (termination_thread_.joinable())
        {
            termination_thread_.join();
        }
    }

    /// @brief Expect termination of the component's process to be requested, and report the termination
    ///        with @p status from another thread, like the OsHandler thread does.
    void expectProcessStopped(IComponent& component, const int32_t status = 0)
    {
        EXPECT_CALL(launcher_, requestTermination(kPid)).WillOnce(Invoke([this, &component, status](osal::ProcessID) {
            termination_thread_ = std::thread([&component, status] {
                EXPECT_EQ(
                    component.tryHandleTermination(ProcessHandle{kPid, nullptr}, status),
                    IComponent::TerminationResult::kIgnore);
            });
            return osal::OsalReturnType::kSuccess;
        }));
    }

    std::unique_ptr<Component> createComponent(std::shared_ptr<configuration::ComponentConfig> config)
    {
        Result<std::unique_ptr<Component>> result = factory_.create(std::move(config));
        EXPECT_TRUE(result.has_value());
        return result.has_value() ? std::move(result).value() : nullptr;
    }

    // Strict mocks ensure that only the actions expected for a config are used.
    StrictMock<osal::MockIProcess> launcher_;
    StrictMock<osal::MockIFileWaiter> file_waiter_;
    StrictMock<MockSupervisionFactory> supervision_factory_;
    NiceMock<MockSafeProcessMapInserter> process_map_;
    ComponentFactory factory_{launcher_, process_map_, file_waiter_, supervision_factory_};
    std::thread termination_thread_;
};

TEST_F(ComponentFactoryTest, CreatedComponentIsInactive)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Given a component configuration with ready condition ProcessStarted. "
        "When the factory creates a component. "
        "Then the created component is not active.");

    auto config = makeConfig(configuration::ProcessStarted{});

    const auto component = createComponent(config);

    ASSERT_NE(component, nullptr);
    EXPECT_FALSE(component->active());
}

TEST_F(ComponentFactoryTest, CreatedComponentIsIdentifiedByConfigName)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Given a component configuration with a name. "
        "When the factory creates a component. "
        "Then the component identifier is the hash of the configured name.");

    auto config = makeConfig(configuration::ProcessStarted{});

    const auto component = createComponent(config);

    ASSERT_NE(component, nullptr);
    EXPECT_EQ(component->getIdentifier(), IdentifierHash{"test_component"});
}

TEST_F(ComponentFactoryTest, ProcessStartedComponentStartsProcessWithoutWaiting)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Given a component created from a configuration with ready condition ProcessStarted. "
        "When the component is activated. "
        "Then the process is started with the component configuration, neither kRunning nor a file is waited for, and "
        "activation succeeds.");

    auto config = makeConfig(configuration::ProcessStarted{});
    const auto component = createComponent(config);
    ASSERT_NE(component, nullptr);

    // The process is started with the component's config, and neither
    // kRunning nor a file is waited for.
    EXPECT_CALL(launcher_, startProcess(_, _, Ref(*config)))
        .WillOnce(DoAll(SetArgReferee<0>(kPid), Return(osal::OsalReturnType::kSuccess)));

    EXPECT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kSuccess);
    EXPECT_TRUE(component->active());
}

TEST_F(ComponentFactoryTest, RunningReportedComponentWaitsForkRunningWithReadyTimeout)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Given a component created from a configuration with ready condition RunningReported. "
        "When the component is activated. "
        "Then kRunning is waited for with the configured ready timeout and activation succeeds.");

    auto config = makeConfig(configuration::RunningReported{});
    const auto component = createComponent(config);
    ASSERT_NE(component, nullptr);

    expectProcessStarted(mock_sync);
    EXPECT_CALL(launcher_, waitForkRunning(mock_sync, std::chrono::milliseconds{kReadyTimeoutMs}))
        .WillOnce(Return(osal::OsalReturnType::kSuccess));

    EXPECT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kSuccess);
}

TEST_F(ComponentFactoryTest, RunningReportedComponentFailsWhenkRunningIsNotReported)
{
    RecordProperty("TestType", "fault-injection");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "Given a component created from a configuration with ready condition RunningReported. "
        "When the component is activated and waiting for kRunning fails. "
        "Then the process is stopped and activation fails.");

    auto config = makeConfig(configuration::RunningReported{});
    const auto component = createComponent(config);
    ASSERT_NE(component, nullptr);

    expectProcessStarted(mock_sync);
    EXPECT_CALL(launcher_, waitForkRunning(_, _)).WillOnce(Return(osal::OsalReturnType::kFail));
    expectProcessStopped(*component);

    EXPECT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kFailure);
    EXPECT_FALSE(component->active());
}

TEST_F(ComponentFactoryTest, RunningReportedComponentRetriesWhenkRunningIsNotReported)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Given a component created from a RunningReported configuration with one activation retry. "
        "When the first process does not report kRunning, but the second one does. "
        "Then the first process is stopped, a second process is started and activation succeeds.");

    auto config = makeConfig(configuration::RunningReported{});
    config->deployment_config.activation_attempts = 2U;
    const auto component = createComponent(config);
    ASSERT_NE(component, nullptr);

    EXPECT_CALL(launcher_, startProcess(_, _, _))
        .Times(2)
        .WillRepeatedly(
            DoAll(SetArgReferee<0>(kPid), SetArgReferee<1>(mock_sync), Return(osal::OsalReturnType::kSuccess)));
    EXPECT_CALL(launcher_, waitForkRunning(_, _))
        .WillOnce(Return(osal::OsalReturnType::kFail))
        .WillOnce(Return(osal::OsalReturnType::kSuccess));
    expectProcessStopped(*component);

    EXPECT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kSuccess);
    EXPECT_TRUE(component->active());
}

TEST_F(ComponentFactoryTest, FileStateComponentWaitsForConfiguredFile)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Given a component created from a configuration with a FileState ready condition. "
        "When the component is activated. "
        "Then the configured file, state, ready timeout and polling interval are used to wait and activation "
        "succeeds.");

    const configuration::FileState file_state{"/tmp/ready", configuration::FileExistenceState::Exists, 5ms};
    auto config = makeConfig(file_state);
    const auto component = createComponent(config);
    ASSERT_NE(component, nullptr);

    expectProcessStarted(nullptr);
    EXPECT_CALL(
        file_waiter_,
        waitForFile(
            Eq(score::safecpp::zstring_view{"/tmp/ready"}),
            configuration::FileExistenceState::Exists,
            std::chrono::milliseconds{kReadyTimeoutMs},
            5ms,
            _))
        .WillOnce(Return(osal::OsalReturnType::kSuccess));

    EXPECT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kSuccess);
}

TEST_F(ComponentFactoryTest, FileStateComponentFailsWhenFileWaitFails)
{
    RecordProperty("TestType", "fault-injection");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "Given a component created from a configuration with a FileState ready condition. "
        "When the component is activated and waiting for the file fails. "
        "Then the process is stopped and activation fails.");

    const configuration::FileState file_state{"/tmp/ready", configuration::FileExistenceState::Exists, 5ms};
    auto config = makeConfig(file_state);
    const auto component = createComponent(config);
    ASSERT_NE(component, nullptr);

    expectProcessStarted(nullptr);
    EXPECT_CALL(file_waiter_, waitForFile(_, _, _, _, _)).WillOnce(Return(osal::OsalReturnType::kFail));
    expectProcessStopped(*component);

    EXPECT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kFailure);
    EXPECT_FALSE(component->active());
}

TEST_F(ComponentFactoryTest, FileStateComponentFailsWhenProcessExitsWithZero)
{
    RecordProperty("TestType", "fault-injection");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Given a component created from a configuration with a FileState ready condition. "
        "When its process exits with status 0 before the file has reached its state. "
        "Then the file wait ends early and activation fails, since a termination is never expected with a FileState "
        "ready condition.");

    const configuration::FileState file_state{"/tmp/ready", configuration::FileExistenceState::Exists, 5ms};
    auto config = makeConfig(file_state);
    const auto component = createComponent(config);
    ASSERT_NE(component, nullptr);

    // The process has already exited with 0 when it is tracked.
    expectProcessStarted(nullptr);
    EXPECT_CALL(process_map_, insertIfNotTerminated(kPid, _))
        .WillOnce(Return(SafeProcessMapInsertResult{SafeProcessMapReturnType::kMatched, 0}));
    {
        const InSequence in_sequence;
        EXPECT_CALL(
            file_waiter_,
            waitForFile(
                _, _, std::chrono::milliseconds{kReadyTimeoutMs}, _, Property(&cpp::stop_token::stop_requested, true)))
            .WillOnce(Return(osal::OsalReturnType::kFail));
        EXPECT_CALL(file_waiter_, waitForFile(_, _, Eq(0ms), _, _)).WillOnce(Return(osal::OsalReturnType::kTimeout));
    }

    EXPECT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kFailure);
    EXPECT_FALSE(component->active());
}

TEST_F(ComponentFactoryTest, DelayComponentIsReadyAfterDelay)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Given a component created from a configuration with a Delay ready condition. "
        "When the component is activated. "
        "Then neither kRunning nor a file is waited for, and activation succeeds once the delay has expired.");

    const configuration::Delay delay{10ms};
    auto config = makeConfig(delay);
    const auto component = createComponent(config);
    ASSERT_NE(component, nullptr);

    // The strict mocks fail the test if kRunning or a file is waited for.
    expectProcessStarted(nullptr);

    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kSuccess);
    EXPECT_GE(std::chrono::steady_clock::now() - start, delay.delay);
    EXPECT_TRUE(component->active());
}

TEST_F(ComponentFactoryTest, DelayComponentFailsWhenProcessTerminatesDuringDelay)
{
    RecordProperty("TestType", "fault-injection");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "Given a component created from a configuration with a Delay ready condition. "
        "When its process terminates before the delay has expired. "
        "Then activation fails.");

    const configuration::Delay delay{1000ms};
    auto config = makeConfig(delay);
    const auto component = createComponent(config);
    ASSERT_NE(component, nullptr);

    // The process has already terminated when it is tracked, so the termination is handled during start.
    expectProcessStarted(nullptr);
    EXPECT_CALL(process_map_, insertIfNotTerminated(kPid, component.get()))
        .WillOnce(Return(SafeProcessMapInsertResult{SafeProcessMapReturnType::kMatched, 1}));

    EXPECT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kFailure);
    EXPECT_FALSE(component->active());
}

TEST_F(ComponentFactoryTest, DelayComponentFailsWhenProcessExitsWithZero)
{
    RecordProperty("TestType", "fault-injection");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Given a component created from a configuration with a Delay ready condition. "
        "When its process exits with status 0 before the delay has expired. "
        "Then activation fails, since a termination is never expected with a Delay ready condition.");

    const configuration::Delay delay{1000ms};
    auto config = makeConfig(delay);
    const auto component = createComponent(config);
    ASSERT_NE(component, nullptr);

    // The process has already exited with 0 when it is tracked.
    expectProcessStarted(nullptr);
    EXPECT_CALL(process_map_, insertIfNotTerminated(kPid, component.get()))
        .WillOnce(Return(SafeProcessMapInsertResult{SafeProcessMapReturnType::kMatched, 0}));

    EXPECT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kFailure);
    EXPECT_FALSE(component->active());
}

TEST_F(ComponentFactoryTest, DeactivateRequestsProcessTermination)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Given an active component created by the factory. "
        "When the component is deactivated. "
        "Then termination of its process is requested, and deactivation succeeds once it terminated.");

    auto config = makeConfig(configuration::ProcessStarted{});
    const auto component = createComponent(config);
    ASSERT_NE(component, nullptr);
    expectProcessStarted(nullptr);
    ASSERT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kSuccess);

    expectProcessStopped(*component);

    EXPECT_EQ(component->deactivate(cpp::stop_token{}), IComponent::RequestResult::kSuccess);
    EXPECT_FALSE(component->active());
}

TEST_F(ComponentFactoryTest, StartFailureFailsActivation)
{
    RecordProperty("TestType", "fault-injection");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "Given a component created by the factory. "
        "When the component is activated and starting the process fails. "
        "Then activation fails and the component is not active.");

    auto config = makeConfig(configuration::ProcessStarted{});
    const auto component = createComponent(config);
    ASSERT_NE(component, nullptr);

    EXPECT_CALL(launcher_, startProcess(_, _, _)).WillOnce(Return(osal::OsalReturnType::kFail));

    EXPECT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kFailure);
    EXPECT_FALSE(component->active());
}

TEST_F(ComponentFactoryTest, SupervisedComponentSetsUpAliveSupervision)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Given a supervised component configuration with alive supervision. "
        "When the factory creates a component. "
        "Then alive supervision is constructed with the component name and uid.");

    auto config = makeConfig(configuration::RunningReported{});
    std::get<configuration::ProcessConfig>(config->process).alive_supervision =
        configuration::ComponentAliveSupervision{};

    EXPECT_CALL(supervision_factory_, constructSupervision(IdentifierHash{"test_component"}, 1000U, _))
        .WillOnce(Return(ByMove(nullptr)));

    const auto component = createComponent(config);

    EXPECT_NE(component, nullptr);
}

TEST_F(ComponentFactoryTest, ProcessExitedComponentIsReadyOnceProcessTerminatedSuccessfully)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Given a component created from a configuration with ready condition ProcessExited. "
        "When the component is activated and its process terminates with status 0. "
        "Then kRunning is not waited for, and activation succeeds.");

    auto config = makeConfig(configuration::ProcessExited{});
    const auto component = createComponent(config);
    ASSERT_NE(component, nullptr);

    // The process has already terminated when it is tracked, so the termination is handled during start.
    expectProcessStarted(mock_sync);
    EXPECT_CALL(process_map_, insertIfNotTerminated(kPid, component.get()))
        .WillOnce(Return(SafeProcessMapInsertResult{SafeProcessMapReturnType::kMatched, 0}));

    EXPECT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kSuccess);
    EXPECT_TRUE(component->active());
}

TEST_F(ComponentFactoryTest, ProcessExitedComponentWaitsForTermination)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Given a component created from a configuration with ready condition ProcessExited. "
        "When the component is activated and its process does not terminate. "
        "Then activation times out after the ready timeout and the process is stopped.");

    auto config = makeConfig(configuration::ProcessExited{});
    config->deployment_config.ready_timeout_ms = 1U;
    const auto component = createComponent(config);
    ASSERT_NE(component, nullptr);

    expectProcessStarted(nullptr);
    expectProcessStopped(*component);

    EXPECT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kTimeout);
    EXPECT_FALSE(component->active());
}

TEST_F(ComponentFactoryTest, ComponentKeepsConfigAlive)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Given a component created from a configuration which the caller no longer holds. "
        "When the component is activated. "
        "Then the configuration is still alive and used to start the process.");

    std::shared_ptr<configuration::ComponentConfig> config = makeConfig(configuration::ProcessStarted{});
    const std::weak_ptr<configuration::ComponentConfig> weak_config = config;

    const auto component = createComponent(std::move(config));
    ASSERT_NE(component, nullptr);

    // The start action reads the config owned by the component.
    EXPECT_FALSE(weak_config.expired());
    EXPECT_CALL(launcher_, startProcess(_, _, Field(&configuration::ComponentConfig::name, "test_component")))
        .WillOnce(DoAll(SetArgReferee<0>(kPid), Return(osal::OsalReturnType::kSuccess)));

    EXPECT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kSuccess);
}

TEST_F(ComponentFactoryTest, NullConfigIsRejected)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "Given a null configuration. "
        "When the factory creates a component. "
        "Then the factory terminates with an assertion.");

    EXPECT_DEATH(static_cast<void>(factory_.create(nullptr)), "");
}

TEST_F(ComponentFactoryTest, ComponentRemainsUsableAfterFactoryIsDestroyed)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Given a component whose factory has been destroyed. "
        "When the component is activated. "
        "Then activation succeeds.");

    auto config = makeConfig(configuration::ProcessStarted{});
    std::unique_ptr<Component> component;
    {
        const ComponentFactory scoped_factory{launcher_, process_map_, file_waiter_, supervision_factory_};
        Result<std::unique_ptr<Component>> result = scoped_factory.create(config);
        ASSERT_TRUE(result.has_value());
        component = std::move(result).value();
    }

    expectProcessStarted(nullptr);

    EXPECT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kSuccess);
}

TEST_F(ComponentFactoryTest, ActivatedComponentTracksItsProcess)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Given a component created from a process configuration. "
        "When the component is activated. "
        "Then its started process is inserted into the process map together with the component, so that the "
        "termination of the process is reported to it.");

    auto config = makeConfig(configuration::ProcessStarted{});
    const auto component = createComponent(config);
    ASSERT_NE(component, nullptr);

    expectProcessStarted(nullptr);
    EXPECT_CALL(process_map_, insertIfNotTerminated(kPid, component.get()))
        .WillOnce(Return(SafeProcessMapInsertResult{SafeProcessMapReturnType::kInserted}));

    EXPECT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kSuccess);
}

TEST_F(ComponentFactoryTest, ComponentActivationFailsWhenProcessCannotBeTracked)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "Given a component created from a process configuration. "
        "When the component is activated and its process cannot be inserted into the process map. "
        "Then the process is force stopped and activation fails.");

    auto config = makeConfig(configuration::ProcessStarted{});
    const auto component = createComponent(config);
    ASSERT_NE(component, nullptr);

    expectProcessStarted(nullptr);
    EXPECT_CALL(process_map_, insertIfNotTerminated(kPid, component.get()))
        .WillOnce(Return(SafeProcessMapInsertResult{SafeProcessMapReturnType::kInsertionError}));
    EXPECT_CALL(launcher_, forceTermination(kPid)).WillOnce(Return(osal::OsalReturnType::kSuccess));

    EXPECT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kFailure);
    EXPECT_FALSE(component->active());
}

TEST_F(ComponentFactoryTest, ComponentWithoutProcessIsReadyWithoutStartingAnything)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Given a component created from a configuration without a process and without a ready condition. "
        "When the component is activated and deactivated. "
        "Then no process is started or stopped, and both requests succeed.");

    const auto component = createComponent(makeConfigWithoutProcess(std::monostate{}));
    ASSERT_NE(component, nullptr);

    // The strict launcher mock fails the test if a process is started or stopped.
    EXPECT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kSuccess);
    EXPECT_TRUE(component->active());
    EXPECT_EQ(component->deactivate(cpp::stop_token{}), IComponent::RequestResult::kSuccess);
    EXPECT_FALSE(component->active());
}

TEST_F(ComponentFactoryTest, ComponentWithoutProcessWaitsForConfiguredFile)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Given a component created from a configuration without a process and with a FileState ready condition. "
        "When the component is activated. "
        "Then no process is started, the file is waited for with the ready timeout, and activation succeeds.");

    const configuration::FileState file_state{"/dev/gpu0", configuration::FileExistenceState::Exists, 5ms};
    const auto component = createComponent(makeConfigWithoutProcess(file_state));
    ASSERT_NE(component, nullptr);

    EXPECT_CALL(
        file_waiter_,
        waitForFile(
            Eq(score::safecpp::zstring_view{"/dev/gpu0"}),
            configuration::FileExistenceState::Exists,
            std::chrono::milliseconds{kReadyTimeoutMs},
            5ms,
            _))
        .WillOnce(Return(osal::OsalReturnType::kSuccess));

    EXPECT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kSuccess);
    EXPECT_TRUE(component->active());
}

TEST_F(ComponentFactoryTest, ComponentWithoutProcessIsReadyAfterDelay)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Given a component created from a configuration without a process and with a Delay ready condition. "
        "When the component is activated. "
        "Then no process is started, and activation succeeds once the delay has expired.");

    const configuration::Delay delay{10ms};
    const auto component = createComponent(makeConfigWithoutProcess(delay));
    ASSERT_NE(component, nullptr);

    // The strict launcher mock fails the test if a process is started.
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(component->activate(cpp::stop_token{}), IComponent::RequestResult::kSuccess);
    EXPECT_GE(std::chrono::steady_clock::now() - start, delay.delay);
    EXPECT_TRUE(component->active());
}

TEST_F(ComponentFactoryTest, ComponentWithoutProcessIsNotSupervised)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Given a configuration without a process. "
        "When the factory creates a component. "
        "Then no alive supervision is constructed.");

    // The strict supervision factory mock fails the test if supervision is constructed.
    const auto component = createComponent(makeConfigWithoutProcess(std::monostate{}));

    EXPECT_NE(component, nullptr);
}

class ComponentFactoryProcessReadyConditionTest : public ComponentFactoryTest,
                                                  public WithParamInterface<configuration::ReadyCondition>
{
};

TEST_P(ComponentFactoryProcessReadyConditionTest, ComponentWithoutProcessIsRejected)
{
    RecordProperty("TestType", "fault-injection");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty(
        "Description",
        "Given a configuration without a process, but with a ready condition which requires a process. "
        "When the factory creates a component. "
        "Then creation fails with kInvalidArguments.");

    const Result<std::unique_ptr<Component>> result = factory_.create(makeConfigWithoutProcess(GetParam()));

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kInvalidArguments);
}

INSTANTIATE_TEST_SUITE_P(
    ReadyConditionsRequiringProcess,
    ComponentFactoryProcessReadyConditionTest,
    Values(
        configuration::ReadyCondition{configuration::ProcessStarted{}},
        configuration::ReadyCondition{configuration::RunningReported{}},
        configuration::ReadyCondition{configuration::ProcessExited{}}));

}  // namespace
}  // namespace score::mw::lifecycle::internal
