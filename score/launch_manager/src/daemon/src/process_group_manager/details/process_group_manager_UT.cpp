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

#include "score/mw/launch_manager/process_group_manager/process_group_manager.hpp"

#include "score/mw/launch_manager/alive_monitor/mock_alive_monitor.hpp"
#include "score/mw/launch_manager/alive_monitor/mock_alive_supervision_handle.hpp"
#include "score/mw/launch_manager/alive_monitor/mock_supervision_factory.hpp"
#include "score/mw/launch_manager/osal/ipc_comms.hpp"
#include "score/mw/launch_manager/process_group_manager/mock_iprocess.hpp"
#include "score/mw/launch_manager/recovery_client/mock_recovery_client.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <sched.h>
#include <unistd.h>
#include <signal.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <future>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

#include "score/mw/launch_manager/configuration/config.hpp"

using namespace testing;

namespace score::mw::lifecycle::internal
{
namespace
{

using namespace configuration;
using saf::daemon::MockAliveMonitor;

Config makeMinimalConfig(ApplicationType application_type = ApplicationType::Native)
{
    ComponentConfig component;
    component.name = "comp_a";
    component.component_properties.application_profile.application_type = application_type;
    component.component_properties.application_profile.is_self_terminating = true;
    component.component_properties.ready_condition = ReadyCondition{ProcessState::Running};
    component.deployment_config.ready_timeout_ms = 500U;
    component.deployment_config.shutdown_timeout_ms = 500U;
    component.deployment_config.process_command = configuration::ProcessCommand{"/bin/true", {}};
    component.deployment_config.working_dir = "/workspaces/lifecycle";
    component.deployment_config.sandbox.uid = getuid();
    component.deployment_config.sandbox.gid = getgid();
    component.deployment_config.sandbox.scheduling_policy = SCHED_OTHER;
    component.deployment_config.sandbox.scheduling_priority = 0;

    RunTargetConfig startup;
    startup.name = "Startup";
    startup.depends_on = {"comp_a"};
    startup.transition_timeout_ms = 5000U;
    startup.recovery_action.run_target = "fallback_run_target";

    FallbackRunTargetConfig fallback;
    fallback.transition_timeout_ms = 1500U;

    AliveSupervisionConfig alive;
    alive.evaluation_cycle_ms = 500U;

    std::vector<ComponentConfig> components;
    components.push_back(std::move(component));

    // Shutdown always transitions to the "Off" Run Target, so the configuration must provide one.
    RunTargetConfig off;
    off.name = "Off";
    off.transition_timeout_ms = 5000U;

    std::vector<RunTargetConfig> run_targets;
    run_targets.push_back(std::move(startup));
    run_targets.push_back(std::move(off));

    return ConfigBuilder{}
        .setComponents(std::move(components))
        .setRunTargets(std::move(run_targets))
        .setInitialRunTarget("Startup")
        .setFallbackRunTarget(std::move(fallback))
        .setAliveSupervision(alive)
        .build();
}

class ProcessGroupManagerWatchdogTest : public Test
{
  protected:
    static constexpr osal::ProcessID kMockPid = 100;

    /// @brief Application type of the single component
    /// @details can be overriden by inherted test classes.
    virtual ApplicationType applicationType() const
    {
        return ApplicationType::Native;
    }

    void expectNormalStartup()
    {
        EXPECT_CALL(*alive_monitor_, init()).WillOnce(Return(true));
        EXPECT_CALL(*alive_monitor_, startMonitoring());
    }

    void SetUp() override
    {
        RecordProperty("TestType", "unit-test");
        RecordProperty("DerivationTechnique", "explorative-testing");

        auto alive_monitor = std::make_unique<NiceMock<MockAliveMonitor>>();
        alive_monitor_ = alive_monitor.get();
        ON_CALL(*alive_monitor_, getSupervisionFactory).WillByDefault(ReturnRef(factory_));

        auto recovery_client = std::make_shared<NiceMock<MockRecoveryClient>>();
        recovery_client_ = recovery_client.get();
        // Capture the callback the ProcessGroupManager registers so tests can inject recovery
        // requests as if they came from the Alive Monitor.
        ON_CALL(*recovery_client_, setRecoveryRequestCallback(_)).WillByDefault(SaveArg<0>(&recovery_callback_));
        ON_CALL(*recovery_client_, sendRecoveryRequest(_, _)).WillByDefault(Return(true));

        ON_CALL(factory_, constructSupervision).WillByDefault(InvokeWithoutArgs([]() {
            auto publisher = std::make_unique<NiceMock<MockAliveSupervisionHandle>>();
            ON_CALL(*publisher, activateSupervision).WillByDefault(Return(true));
            ON_CALL(*publisher, deactivateSupervision).WillByDefault(Return(true));
            return publisher;
        }));

        // A reporting component waits on and posts to the semaphore, so it must be initialised.
        ASSERT_EQ(sync_->send_sync_.init(0U, false), osal::OsalReturnType::kSuccess);

        // Mock the proc launcher calls
        auto process_interface = std::make_unique<NiceMock<osal::MockIProcess>>();
        process_interface_ = process_interface.get();
        ON_CALL(*process_interface_, startProcess)
            .WillByDefault(
                DoAll(SetArgReferee<0>(kMockPid), SetArgReferee<1>(sync_), Return(osal::OsalReturnType::kSuccess)));
        ON_CALL(*process_interface_, waitForkRunning).WillByDefault(Return(osal::OsalReturnType::kSuccess));
        ON_CALL(*process_interface_, requestTermination).WillByDefault(Return(osal::OsalReturnType::kSuccess));
        ON_CALL(*process_interface_, forceTermination).WillByDefault(Return(osal::OsalReturnType::kFail));

        auto config = makeMinimalConfig(applicationType());

        process_group_manager_ = std::make_unique<ProcessGroupManager>(
            config.takeGraph(), std::move(alive_monitor), std::move(recovery_client), std::move(process_interface));
    }

    void TearDown() override
    {
        process_group_manager_->deinitialize();
        // The components share the semaphore, so they are destroyed before it is deinitialised.
        process_group_manager_.reset();
        static_cast<void>(sync_->send_sync_.deinit());
    }

    /// @brief Shared memory of a started process. The launcher is mocked, so only the semaphore is used.
    alignas(osal::IpcCommsSync) std::array<std::byte, sizeof(osal::IpcCommsSync)> sync_buffer_{};
    const osal::IpcCommsP sync_{reinterpret_cast<osal::IpcCommsSync*>(sync_buffer_.data()), [](osal::IpcCommsSync*) {
                                }};
    MockAliveMonitor* alive_monitor_{};
    MockRecoveryClient* recovery_client_{};
    IRecoveryClient::RecoveryRequestCallback recovery_callback_{};
    osal::MockIProcess* process_interface_{};
    NiceMock<MockSupervisionFactory> factory_{};
    std::unique_ptr<ProcessGroupManager> process_group_manager_;
};

/// @brief Tests in which the Launch Manager terminates. gtest runs test suites ending in "DeathTest" first.
/// @details The ProcessGroupManager is created in the death test statement by calling
/// ProcessGroupManagerWatchdogTest::SetUp(), so it only exists in the child process. The parent process creates nothing
/// and only checks how the child died.
class ProcessGroupManagerWatchdogDeathTest : public ProcessGroupManagerWatchdogTest
{
  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "unit-test");
        RecordProperty("DerivationTechnique", "explorative-testing");
    }

    void TearDown() override
    {
        // Nothing was created in this process.
    }
};

TEST_F(ProcessGroupManagerWatchdogDeathTest, GivenMinimalConfig_ExpectAbort_WhenRecoveryClientOverflowsDuringRunCall)
{
    // Given
    // More than the component event queue can hold (capacity == number of OS processes * 3; makeMinimalConfig has a
    // single component)
    constexpr int kNumRecoveryRequests = 16;

    // The ProcessGroupManager runs worker threads, so the death test re-executes the test binary instead of forking.
    ::testing::GTEST_FLAG(death_test_style) = "threadsafe";

    // Expected
    // run() aborts the Launch Manager when it observes the overflow.
    EXPECT_EXIT(
        {
            // If the overflow is not detected, SIGALRM terminates the child instead of SIGABRT and the test fails.
            alarm(10U);
            // Redirect logs to stdout so EXPECT_EXIT can match them.
            static_cast<void>(dup2(STDERR_FILENO, STDOUT_FILENO));
            ProcessGroupManagerWatchdogTest::SetUp();
            expectNormalStartup();

            // When
            static_cast<void>(process_group_manager_->initialize());

            // Deliver more recovery requests than the component event queue can hold,
            // forcing the queue to drop events and latch its sticky overflow flag.
            for (int i = 0; i < kNumRecoveryRequests; ++i)
            {
                recovery_callback_(IdentifierHash{"comp_a"}, std::chrono::nanoseconds{0});
            }

            static_cast<void>(process_group_manager_->run());
        },
        KilledBySignal(SIGABRT),
        "ComponentEventQueue overflow");
}

class ProcessGroupManagerReportingTest : public ProcessGroupManagerWatchdogTest
{
  protected:
    ApplicationType applicationType() const override
    {
        return ApplicationType::Reporting;
    }
};

TEST_F(ProcessGroupManagerReportingTest, GetActiveRunTargetAndSetRequestedRunTargetDuringRun)
{
    RecordProperty(
        "Description",
        "Verify getActiveRunTarget and setRequestedRunTarget complete correctly via event queue during run().");
    expectNormalStartup();
    EXPECT_CALL(*alive_monitor_, stopMonitoring()).Times(1);

    // mocks the waitForkRunning and waits inside so that code while PGM is
    // in transition can be tested
    std::promise<void> release_running;
    auto release_future = release_running.get_future().share();
    ON_CALL(*process_interface_, waitForkRunning).WillByDefault([release_future](auto&&...) {
        release_future.wait();
        return osal::OsalReturnType::kSuccess;
    });

    ASSERT_TRUE(process_group_manager_->initialize());

    std::thread run_thread([this]() {
        process_group_manager_->run();
    });

    auto active_result = process_group_manager_->getActiveRunTarget();
    EXPECT_FALSE(active_result.has_value());
    EXPECT_EQ(active_result.error(), ExecErrc::kActivationInProgress);

    auto set_result = process_group_manager_->setRequestedRunTarget(IdentifierHash{"InvalidTarget"}, false);
    EXPECT_FALSE(set_result.has_value());
    EXPECT_EQ(set_result.error(), ExecErrc::kRunTargetDoesntExist);

    release_running.set_value();
    process_group_manager_->cancel();
    run_thread.join();
}

TEST_F(ProcessGroupManagerWatchdogTest, GetActiveRunTargetWhenStoppedReturnsShuttingDownErrorPromptly)
{
    RecordProperty(
        "Description",
        "Verify getActiveRunTarget and setRequestedRunTarget return error promptly without deadlock when stopped.");
    expectNormalStartup();
    EXPECT_CALL(*alive_monitor_, stopMonitoring()).Times(2);

    ASSERT_TRUE(process_group_manager_->initialize());
    process_group_manager_->deinitialize();

    auto active_result = process_group_manager_->getActiveRunTarget();
    EXPECT_FALSE(active_result.has_value());
    EXPECT_EQ(active_result.error(), ExecErrc::kShuttingDown);

    auto set_result = process_group_manager_->setRequestedRunTarget(IdentifierHash{"Startup"}, false);
    EXPECT_FALSE(set_result.has_value());
    EXPECT_EQ(set_result.error(), ExecErrc::kShuttingDown);
}

TEST_F(ProcessGroupManagerReportingTest, RequestsAfterRunExitedReturnShuttingDown)
{
    RecordProperty(
        "Description",
        "Verify getActiveRunTarget and setRequestedRunTarget return kShuttingDown after run() has exited.");
    expectNormalStartup();
    EXPECT_CALL(*alive_monitor_, stopMonitoring()).Times(1);

    std::promise<void> release_running;
    auto release_future = release_running.get_future().share();
    ON_CALL(*process_interface_, waitForkRunning).WillByDefault([release_future](auto&&...) {
        release_future.wait();
        return osal::OsalReturnType::kSuccess;
    });

    ASSERT_TRUE(process_group_manager_->initialize());

    std::thread run_thread([this]() {
        process_group_manager_->run();
    });

    release_running.set_value();
    process_group_manager_->cancel();
    run_thread.join();

    auto set_result = process_group_manager_->setRequestedRunTarget(IdentifierHash{"Startup"}, false);
    EXPECT_FALSE(set_result.has_value());
    EXPECT_EQ(set_result.error(), ExecErrc::kShuttingDown);

    auto active_result = process_group_manager_->getActiveRunTarget();
    EXPECT_FALSE(active_result.has_value());
    EXPECT_EQ(active_result.error(), ExecErrc::kShuttingDown);
}

}  // namespace
}  // namespace score::mw::lifecycle::internal
