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
#include "score/mw/launch_manager/process_group_manager/details/process/mock_iprocess.hpp"
#include "score/mw/launch_manager/recovery_client/mock_recovery_client.h"
#include "score/mw/launch_manager/watchdog/mock_critical_error.hpp"
#include "score/mw/launch_manager/watchdog/mock_iwatchdog.hpp"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <sched.h>
#include <unistd.h>
#include <signal.h>
#include <array>
#include <atomic>
#include <cerrno>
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
std::unique_ptr<MockGraph> g_mock_graph;
std::unique_ptr<MockProcessMonitor> g_mock_process_monitor;

namespace
{

using namespace configuration;
using namespace watchdog;
using saf::daemon::MockAliveMonitor;

ComponentConfig makeComponentConfig(std::string name)
{
    ComponentConfig component;
    component.name = std::move(name);
    component.component_properties.application_profile.application_type = ApplicationType::Native;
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
    return component;
}

std::vector<RunTargetConfig> makeStandardRunTargets(std::string_view first_depends_on)
{
    RunTargetConfig startup;
    startup.name = "Startup";
    startup.depends_on = {std::string(first_depends_on)};
    startup.transition_timeout_ms = 5000U;
    startup.recovery_action.run_target = "fallback_run_target";

    RunTargetConfig off;
    off.name = "Off";
    off.transition_timeout_ms = 5000U;

    std::vector<RunTargetConfig> run_targets;
    run_targets.push_back(std::move(startup));
    run_targets.push_back(std::move(off));
    return run_targets;
}

AliveSupervisionConfig makeStandardAliveSupervision()
{
    AliveSupervisionConfig alive;
    alive.evaluation_cycle_ms = 500U;
    return alive;
}

FallbackRunTargetConfig makeStandardFallback()
{
    FallbackRunTargetConfig fallback;
    fallback.transition_timeout_ms = 1500U;
    return fallback;
}

Config makeMinimalConfig(ApplicationType application_type = ApplicationType::Native)
{
    ComponentConfig component = makeComponentConfig("comp_a");
    component.component_properties.application_profile.application_type = application_type;

    std::vector<ComponentConfig> components;
    components.push_back(std::move(component));

    return ConfigBuilder{}
        .setComponents(std::move(components))
        .setRunTargets(makeStandardRunTargets("comp_a"))
        .setInitialRunTarget("Startup")
        .setFallbackRunTarget(makeStandardFallback())
        .setAliveSupervision(makeStandardAliveSupervision())
        .setWorkerThreads(4U)
        .build();
}

class EmptyTest : public Test
{
  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "unit-test");
        RecordProperty("DerivationTechnique", "explorative-testing");
    }
};

class ProcessGroupManagerTest : public Test
{
  protected:
    /// @brief Application type of the single component
    /// @details can be overriden by inherted test classes.
    virtual ApplicationType applicationType() const
    {
        return ApplicationType::Native;
    }

    virtual std::unique_ptr<MockWatchdog> makeWatchdog()
    {
        return std::make_unique<NiceMock<MockWatchdog>>();
    }

    virtual std::unique_ptr<MockGraph> makeGraph()
    {
        return std::make_unique<NiceMock<MockGraph>>();
    }

    virtual Config makeConfig()
    {
        return makeMinimalConfig(applicationType());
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

        auto watchdog = makeWatchdog();
        watchdog_ = watchdog.get();
        ON_CALL(*watchdog_, init).WillByDefault(Return(true));

        // Mock the proc launcher calls
        auto process_interface = std::make_unique<NiceMock<osal::MockIProcess>>();

        auto config = makeConfig();

        g_mock_graph = makeGraph();
        g_mock_process_monitor = std::make_unique<NiceMock<MockProcessMonitor>>();

        process_group_manager_ = std::make_unique<ProcessGroupManager>(
            config.takeGraph(),
            std::move(alive_monitor),
            std::move(recovery_client),
            std::move(watchdog),
            std::move(process_interface));
    }

    void TearDown() override
    {
        process_group_manager_->deinitialize();
        g_mock_graph.reset();
        g_mock_process_monitor.reset();
    }

    void expectNormalStartup()
    {
        EXPECT_CALL(*alive_monitor_, init()).WillOnce(Return(true));
        EXPECT_CALL(*alive_monitor_, startMonitoring());
        EXPECT_CALL(*watchdog_, init()).WillOnce(Return(true));
    }

    MockAliveMonitor* alive_monitor_{};
    MockRecoveryClient* recovery_client_{};
    IRecoveryClient::RecoveryRequestCallback recovery_callback_{};
    MockWatchdog* watchdog_{};
    osal::MockIProcess* process_interface_{};
    NiceMock<MockSupervisionFactory> factory_{};
    std::unique_ptr<ProcessGroupManager> process_group_manager_;
};

class WatchdogUseTest : public ProcessGroupManagerTest
{
  protected:
    std::unique_ptr<MockWatchdog> makeWatchdog() override
    {
        return std::make_unique<StrictMock<MockWatchdog>>();
    }
};

TEST_F(WatchdogUseTest, GivenMinimalConfig_ExpectWatchdogMethodsCalledInSequence_WhenInitializeCalled)
{
    // Given
    // The minimal configuration is handed to the ProcessGroupManager on construction, in SetUp().

    // Expected
    InSequence sequence;
    expectNormalStartup();
    // deinitialize() (called in TearDown()) disarms the watchdog first, before the other components are stopped.
    EXPECT_CALL(*watchdog_, deinit()).Times(1);
    EXPECT_CALL(*alive_monitor_, stopMonitoring()).Times(1);

    // When
    auto initialize_result = process_group_manager_->initialize();

    // Then
    EXPECT_TRUE(initialize_result);
}

TEST_F(WatchdogUseTest, GivenMinimalConfig_ExpectWatchdogServicePerCycle_WhenRunCalled)
{
    // Expected
    expectNormalStartup();
    // Call cancel() to exit the run() loop after at least one cycle of serviceWatchdog() is called
    EXPECT_CALL(*watchdog_, serviceWatchdog()).Times(AtLeast(1)).WillRepeatedly([this]() {
        process_group_manager_->cancel();
    });
    // Called in deinitialize() after run() returns
    EXPECT_CALL(*watchdog_, deinit()).Times(1);
    EXPECT_CALL(*alive_monitor_, stopMonitoring()).Times(1);

    // When
    ASSERT_TRUE(process_group_manager_->initialize());
    process_group_manager_->run();
}

/// @brief Tests in which the Launch Manager terminates. gtest runs test suites ending in "DeathTest" first.
class ProcessGroupManagerWatchdogDeathTest : public WatchdogUseTest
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

TEST_F(
    ProcessGroupManagerWatchdogDeathTest,
    GivenMinimalConfig_ExpectCriticalError_WhenRecoveryClientOverflowsDuringRunCall)
{
    // Given
    // One more than the component event queue can hold (makeMinimalConfig has a single component)
    constexpr std::size_t kNumRecoveryRequests = ComponentEventQueue::capacityFor(1U) + 1U;

    // Expected
    // onCriticalError() does not return (the default implementation aborts), so run() does not return either and the
    // watchdog is not serviced anymore. The mock behaves the same and names the error type, so the death can be
    // attributed to the expected critical error.
    EXPECT_DEATH(
        {
            WatchdogUseTest::SetUp();
            expectNormalStartup();
            MockCriticalError critical_error;
            EXPECT_CALL(critical_error, onCriticalError(CriticalErrorType::kQueueOverflow, _));
            // The overflow is detected before the watchdog is serviced. If the critical error is missing, leave run()
            // on the first serviceWatchdog(), so that the test fails ("failed to die") instead of running forever.
            EXPECT_CALL(*watchdog_, serviceWatchdog()).WillRepeatedly([this]() {
                process_group_manager_->cancel();
            });

            // When
            static_cast<void>(process_group_manager_->initialize());

            // Deliver more recovery requests than the component event queue can hold,
            // forcing the queue to drop events and latch its sticky overflow flag.
            // run() observes the overflow and reports a critical error.
            for (std::size_t i = 0U; i < kNumRecoveryRequests; ++i)
            {
                recovery_callback_(IdentifierHash{"comp_a"}, std::chrono::nanoseconds{0});
            }

            static_cast<void>(process_group_manager_->run());
        },
        "onCriticalError\\(QueueOverflow\\)");
}

TEST_F(WatchdogUseTest, GivenWatchdogInitFails_ExpectInitializeFails)
{
    // Expected
    EXPECT_CALL(*alive_monitor_, init()).WillOnce(Return(true));
    EXPECT_CALL(*alive_monitor_, startMonitoring());
    EXPECT_CALL(*watchdog_, init()).WillOnce(Return(false));
    // deinitialize() is called in TearDown() even though initialize() failed
    EXPECT_CALL(*watchdog_, deinit()).Times(1);
    EXPECT_CALL(*alive_monitor_, stopMonitoring()).Times(1);

    // When
    auto initialize_result = process_group_manager_->initialize();

    // Then
    EXPECT_FALSE(initialize_result);
}

TEST_F(WatchdogUseTest, GivenMinimalConfig_ExpectWatchdogDeinitialized_WhenDeinitializeCalled)
{
    // Expected
    expectNormalStartup();
    // We are explicitly calling deinitialize() in this test for readability,
    // so deinit() and stop() are expected to be called twice: once in deinitialize() and once in TearDown().
    EXPECT_CALL(*watchdog_, deinit()).Times(2);
    EXPECT_CALL(*alive_monitor_, stopMonitoring()).Times(2);

    // When
    ASSERT_TRUE(process_group_manager_->initialize());
    process_group_manager_->deinitialize();
}

class ProcessGroupManagerReportingTest : public ProcessGroupManagerTest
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
    EXPECT_CALL(*watchdog_, serviceWatchdog()).Times(AtLeast(1));
    EXPECT_CALL(*watchdog_, deinit()).Times(1);
    EXPECT_CALL(*alive_monitor_, stopMonitoring()).Times(1);
    EXPECT_CALL(*g_mock_graph, getState).WillRepeatedly(Return(GraphState::kInTransition));

    ASSERT_TRUE(process_group_manager_->initialize());

    std::thread run_thread([this]() {
        process_group_manager_->run();
    });

    auto active_result = process_group_manager_->getActiveRunTarget();
    ASSERT_FALSE(active_result.has_value());
    EXPECT_EQ(active_result.error(), ExecErrc::kActivationInProgress);

    auto set_result = process_group_manager_->setRequestedRunTarget(IdentifierHash{"InvalidTarget"}, false);
    ASSERT_FALSE(set_result.has_value());
    EXPECT_EQ(set_result.error(), ExecErrc::kRunTargetDoesntExist);

    process_group_manager_->cancel();
    run_thread.join();
}

TEST_F(ProcessGroupManagerTest, GetActiveRunTargetWhenStoppedReturnsShuttingDownErrorPromptly)
{
    RecordProperty(
        "Description",
        "Verify getActiveRunTarget and setRequestedRunTarget return error promptly without deadlock when stopped.");
    expectNormalStartup();
    EXPECT_CALL(*watchdog_, deinit()).Times(2);
    EXPECT_CALL(*alive_monitor_, stopMonitoring()).Times(2);

    ASSERT_TRUE(process_group_manager_->initialize());
    process_group_manager_->deinitialize();

    auto active_result = process_group_manager_->getActiveRunTarget();
    ASSERT_FALSE(active_result.has_value());
    EXPECT_EQ(active_result.error(), ExecErrc::kShuttingDown);

    auto set_result = process_group_manager_->setRequestedRunTarget(IdentifierHash{"Startup"}, false);
    ASSERT_FALSE(set_result.has_value());
    EXPECT_EQ(set_result.error(), ExecErrc::kShuttingDown);
}

TEST_F(ProcessGroupManagerReportingTest, RequestsAfterRunExitedReturnShuttingDown)
{
    RecordProperty(
        "Description",
        "Verify getActiveRunTarget and setRequestedRunTarget return kShuttingDown after run() has exited.");
    expectNormalStartup();
    EXPECT_CALL(*watchdog_, serviceWatchdog()).Times(AnyNumber());
    EXPECT_CALL(*watchdog_, deinit()).Times(1);
    EXPECT_CALL(*alive_monitor_, stopMonitoring()).Times(1);

    ASSERT_TRUE(process_group_manager_->initialize());

    process_group_manager_->cancel();
    process_group_manager_->run();

    auto set_result = process_group_manager_->setRequestedRunTarget(IdentifierHash{"Startup"}, false);
    ASSERT_FALSE(set_result.has_value());
    EXPECT_EQ(set_result.error(), ExecErrc::kShuttingDown);

    auto active_result = process_group_manager_->getActiveRunTarget();
    ASSERT_FALSE(active_result.has_value());
    EXPECT_EQ(active_result.error(), ExecErrc::kShuttingDown);
}

TEST_F(ProcessGroupManagerTest, TooManyProcessesFailsStartup)
{
    RecordProperty("Description", "Verify initialize() fails when more than 1024 processes are configured.");

    std::vector<ComponentConfig> components;
    for (int i = 0; i < 1025; ++i)
    {
        components.push_back(makeComponentConfig("comp_" + std::to_string(i)));
    }

    auto config = ConfigBuilder{}
                      .setComponents(std::move(components))
                      .setRunTargets(makeStandardRunTargets("comp_0"))
                      .setInitialRunTarget("Startup")
                      .setFallbackRunTarget(makeStandardFallback())
                      .setAliveSupervision(makeStandardAliveSupervision())
                      .setWorkerThreads(4U)
                      .build();

    auto pgm = std::make_unique<ProcessGroupManager>(
        config.takeGraph(),
        std::make_unique<NiceMock<MockAliveMonitor>>(),
        std::make_shared<NiceMock<MockRecoveryClient>>(),
        std::make_unique<NiceMock<MockWatchdog>>(),
        std::make_unique<NiceMock<osal::MockIProcess>>());

    // When
    auto initialize_result = pgm->initialize();

    pgm->deinitialize();

    // Then
    EXPECT_FALSE(initialize_result);
}

TEST_F(ProcessGroupManagerTest, AliveMonitorErrorFailsStartup)
{
    RecordProperty("Description", "Verify initialize() fails when more than 1024 processes are configured.");

    EXPECT_CALL(*alive_monitor_, init).WillOnce(Return(false));

    // When
    auto initialize_result = process_group_manager_->initialize();

    // Then
    EXPECT_FALSE(initialize_result);
}

class NoWatchdogConfigurationTest : public ProcessGroupManagerTest
{
  protected:
    Config makeConfig() override
    {
        ComponentConfig component = makeComponentConfig("comp_a");
        component.component_properties.application_profile.application_type = applicationType();

        std::vector<ComponentConfig> components;
        components.push_back(std::move(component));

        return ConfigBuilder{}
            .setComponents(std::move(components))
            .setRunTargets(makeStandardRunTargets("comp_a"))
            .setInitialRunTarget("Startup")
            .setFallbackRunTarget(makeStandardFallback())
            .setAliveSupervision(makeStandardAliveSupervision())
            .setWorkerThreads(4U)
            .build();
    }
};

TEST_F(NoWatchdogConfigurationTest, InitSucceedsWithoutWatchdog)
{
    RecordProperty("Description", "Verify initialize() succeeds even if no watchdog is configured.");

    expectNormalStartup();

    // When
    auto initialize_result = process_group_manager_->initialize();

    // Then
    EXPECT_TRUE(initialize_result);
}

class AllProcessGroupsOffTest : public ProcessGroupManagerTest
{
  protected:
    const std::chrono::milliseconds off_state_transition_timeout_{1000};

    /// @brief Config without a watchdog and enough components to store all the events we want to test (queue size is
    /// based on number of processes)
    Config makeConfig() override
    {
        std::vector<ComponentConfig> components;
        for (int i = 0; i < 10; i++)
        {
            ComponentConfig component = makeComponentConfig("comp_a");
            component.component_properties.application_profile.application_type = applicationType();

            components.push_back(std::move(component));
        }

        return ConfigBuilder{}
            .setComponents(std::move(components))
            .setRunTargets(makeStandardRunTargets("comp_a"))
            .setInitialRunTarget("Startup")
            .setFallbackRunTarget(makeStandardFallback())
            .setAliveSupervision(makeStandardAliveSupervision())
            .setWorkerThreads(4U)
            .build();
    }

    void SetUp() override
    {
        ProcessGroupManagerTest::SetUp();

        ON_CALL(*g_mock_graph, getOffStateTransitionTimeout).WillByDefault(Return(off_state_transition_timeout_));

        expectNormalStartup();
        EXPECT_TRUE(process_group_manager_->initialize());
        process_group_manager_->cancel();  // Skip most of run(), go straight to allProcessGroupsOff()
    }

    template <typename... Ts, typename F>
    void apply_for_each_variant_type(const std::variant<Ts...>* /* unused */, F f)
    {
        using VariantType = std::variant<Ts...>;
        (f(VariantType(std::in_place_type<Ts>)), ...);
    }
};

TEST_F(AllProcessGroupsOffTest, DrainsAllGraphEvents)
{
    RecordProperty("Description", "Verify that all kinds of graph event are drained during a shutdown");

    ASSERT_TRUE(g_mock_process_monitor->event_queue_);
    // Push one of each component event type into the event queue
    apply_for_each_variant_type(static_cast<ComponentEvent*>(nullptr), [](ComponentEvent&& event) {
        static_cast<void>(g_mock_process_monitor->event_queue_->push(std::move(event)));
    });

    ASSERT_FALSE(g_mock_process_monitor->event_queue_->getOverflow());

    GraphState graph_state = GraphState::kAborting;

    EXPECT_CALL(*g_mock_graph, getState).WillRepeatedly([&graph_state]() {
        return graph_state;
    });
    // Graph needs to unblock request events
    EXPECT_CALL(*g_mock_graph, unblockComponentEvent(VariantWith<GetActiveRunTarget>(_), ExecErrc::kShuttingDown));
    EXPECT_CALL(*g_mock_graph, unblockComponentEvent(VariantWith<SetRequestedRunTarget>(_), ExecErrc::kShuttingDown));
    // Graph should handle the rest of the events to get out of its transition
    EXPECT_CALL(*g_mock_graph, handleComponentEvent(_)).Times(AtLeast(1)).WillRepeatedly([&graph_state]() {
        graph_state = GraphState::kUndefinedState;
    });
    // Graph should not handle supervision failures
    EXPECT_CALL(*g_mock_graph, unblockComponentEvent(VariantWith<SupervisionFailure>(_), _)).Times(0);
    EXPECT_CALL(*g_mock_graph, handleComponentEvent(VariantWith<SupervisionFailure>(_))).Times(0);

    process_group_manager_->run();
}

TEST_F(AllProcessGroupsOffTest, DrainsQueuedRequests)
{
    bool stop_pushing_events = false;
    ASSERT_TRUE(g_mock_process_monitor->event_queue_);
    static_cast<void>(g_mock_process_monitor->event_queue_->push(SetRequestedRunTarget{IdentifierHash{"Anything"}}));
    std::thread request_thread{[this, &stop_pushing_events]() {
        while (!stop_pushing_events)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds{1});
            static_cast<void>(
                g_mock_process_monitor->event_queue_->push(SetRequestedRunTarget{IdentifierHash{"Anything"}}));
        }
    }};

    EXPECT_CALL(*g_mock_graph, getState).WillRepeatedly(Return(GraphState::kSuccess));

    process_group_manager_->run();
    stop_pushing_events = true;
    request_thread.join();
    SUCCEED();
}

TEST_F(AllProcessGroupsOffTest, GraphAlreadyTransitioningToOff)
{
    RecordProperty(
        "Description",
        "Verify that if the graph is already transitioning to off during a shutdown, that transition is not cancelled");

    EXPECT_CALL(*g_mock_graph, isTransitioningToOff).WillOnce(Return(true));
    EXPECT_CALL(*g_mock_graph, getState).WillRepeatedly(Return(GraphState::kSuccess));

    EXPECT_CALL(*g_mock_graph, cancel).Times(0);
    EXPECT_CALL(*g_mock_graph, forceKillProcesses)
        .Times(0);  // We simulate the transition completing instantly, shutdown should be graceful.

    process_group_manager_->run();
}

TEST_F(AllProcessGroupsOffTest, TransitionToOffTimesOut)
{
    RecordProperty("Description", "Verify that if cancelling a transition times out, shutdown is forced");

    GraphState graph_state = GraphState::kSuccess;

    EXPECT_CALL(*g_mock_graph, getState).WillRepeatedly([&graph_state]() {
        return graph_state;
    });
    EXPECT_CALL(*g_mock_graph, startTransitionToOffState).WillOnce([&graph_state]() {
        graph_state = GraphState::kInTransition;
        return true;
    });
    EXPECT_CALL(*g_mock_graph, cancelTransitionIfTimedOut).WillOnce([&graph_state]() {
        graph_state = GraphState::kUndefinedState;
        return true;
    });

    EXPECT_CALL(*g_mock_graph, forceKillProcesses);

    process_group_manager_->run();
}

class ProcessGroupHandlerTest : public ProcessGroupManagerTest
{
  protected:
    const std::chrono::milliseconds off_state_transition_timeout_{1000};

    /// @brief Config without a watchdog
    Config makeConfig() override
    {
        std::vector<ComponentConfig> components{};
        ComponentConfig component = makeComponentConfig("comp_a");
        component.component_properties.application_profile.application_type = applicationType();

        components.push_back(std::move(component));

        return ConfigBuilder{}
            .setComponents(std::move(components))
            .setRunTargets(makeStandardRunTargets("comp_a"))
            .setInitialRunTarget("Startup")
            .setFallbackRunTarget(makeStandardFallback())
            .setAliveSupervision(makeStandardAliveSupervision())
            .setWorkerThreads(4U)
            .build();
    }

    void SetUp() override
    {
        ProcessGroupManagerTest::SetUp();

        ON_CALL(*g_mock_graph, getOffStateTransitionTimeout).WillByDefault(Return(off_state_transition_timeout_));

        expectNormalStartup();
        EXPECT_TRUE(process_group_manager_->initialize());
        ON_CALL(*watchdog_, serviceWatchdog).WillByDefault([this]() {
            process_group_manager_->cancel();
        });  // Only do one iteration of run()
    }
};

TEST_F(ProcessGroupHandlerTest, StartTransitionFromStateManager)
{
    RecordProperty("Description", "Verify that requests from the state manager start transitions");

    PendingTransition pending_transition{};
    const IdentifierHash desired_target{"RunTarget"};
    ON_CALL(*g_mock_graph, setPendingState)
        .WillByDefault([&pending_transition](IdentifierHash new_state, RunTargetActivationSource source) {
            IdentifierHash old_state = pending_transition.run_target;
            pending_transition = {new_state, source};
            return old_state;
        });
    ON_CALL(*g_mock_graph, getPendingTransition).WillByDefault(Return(pending_transition));

    CompletionSlot<Result<void>> completion_slot{};
    auto request = SetRequestedRunTarget{desired_target, &completion_slot, false};
    ASSERT_TRUE(g_mock_process_monitor->event_queue_->push(request));

    EXPECT_CALL(*g_mock_graph, isValidRunTarget).WillOnce(Return(true));
    EXPECT_CALL(*g_mock_graph, getState).WillRepeatedly(Return(GraphState::kSuccess));

    EXPECT_CALL(*g_mock_graph, startTransition(desired_target, RunTargetActivationSource::kStateManagerRequest))
        .WillOnce(Return(true));
    process_group_manager_->run();
}

TEST_F(ProcessGroupHandlerTest, WaitingOnGraph)
{
    RecordProperty(
        "Description",
        "Verify that requests from the state manager do not start transitions while the graph is recovering.");

    PendingTransition pending_transition{};
    const IdentifierHash desired_target{"RunTarget"};
    ON_CALL(*g_mock_graph, setPendingState)
        .WillByDefault([&pending_transition](IdentifierHash new_state, RunTargetActivationSource source) {
            IdentifierHash old_state = pending_transition.run_target;
            pending_transition = {new_state, source};
            return old_state;
        });
    ON_CALL(*g_mock_graph, getPendingTransition).WillByDefault(Return(pending_transition));

    CompletionSlot<Result<void>> completion_slot{};
    auto request = SetRequestedRunTarget{desired_target, &completion_slot, false};
    ASSERT_TRUE(g_mock_process_monitor->event_queue_->push(request));

    EXPECT_CALL(*g_mock_graph, isValidRunTarget).WillOnce(Return(true));
    EXPECT_CALL(*g_mock_graph, getState).WillRepeatedly(Return(GraphState::kComponentRecovery));

    EXPECT_CALL(*g_mock_graph, startTransition).Times(0);
    process_group_manager_->run();
}

TEST_F(ProcessGroupHandlerTest, TransitionsAreQueued)
{
    RecordProperty(
        "Description",
        "Verify that requests pushed to the event queue due to a transition in progress are processed and start "
        "transitions");

    PendingTransition pending_transition{};
    const IdentifierHash desired_target{"RunTarget"};
    ON_CALL(*g_mock_graph, setPendingState)
        .WillByDefault([&pending_transition](IdentifierHash new_state, RunTargetActivationSource source) {
            IdentifierHash old_state = pending_transition.run_target;
            pending_transition = {new_state, source};
            return old_state;
        });
    ON_CALL(*g_mock_graph, getPendingTransition).WillByDefault([&pending_transition]() {
        return pending_transition;
    });

    CompletionSlot<Result<void>> completion_slot{};
    auto request = SetRequestedRunTarget{desired_target, &completion_slot, false};
    ASSERT_TRUE(g_mock_process_monitor->event_queue_->push(request));

    EXPECT_CALL(*g_mock_graph, isValidRunTarget).WillOnce(Return(true));
    // Simulate being in transition initially, but that transition completes just after the request.
    int get_state_count = 0;
    EXPECT_CALL(*g_mock_graph, getState).Times(AtLeast(1)).WillRepeatedly([&get_state_count]() {
        get_state_count++;
        if (get_state_count <= 2)
        {
            return GraphState::kInTransition;
        }
        return GraphState::kSuccess;
    });
    EXPECT_CALL(*g_mock_graph, startTransition(desired_target, RunTargetActivationSource::kStateManagerRequest))
        .WillOnce(Return(true));
    process_group_manager_->run();
}

TEST_F(ProcessGroupHandlerTest, QueuedTransitionToTheSameTargetIsIgnored)
{
    RecordProperty("Description", "Verify that a queued request to the run target the graph is already in is ignored");

    PendingTransition pending_transition{};
    const IdentifierHash desired_target{"RunTarget"};
    ON_CALL(*g_mock_graph, setPendingState)
        .WillByDefault([&pending_transition](IdentifierHash new_state, RunTargetActivationSource source) {
            IdentifierHash old_state = pending_transition.run_target;
            pending_transition = {new_state, source};
            return old_state;
        });
    ON_CALL(*g_mock_graph, getPendingTransition).WillByDefault(Return(pending_transition));

    ON_CALL(*g_mock_graph, getRequestedRunTarget)
        .WillByDefault(Return(desired_target));  // Already transitioning to/in target

    CompletionSlot<Result<void>> completion_slot{};
    auto request = SetRequestedRunTarget{desired_target, &completion_slot, false};
    ASSERT_TRUE(g_mock_process_monitor->event_queue_->push(request));

    EXPECT_CALL(*g_mock_graph, isValidRunTarget).WillOnce(Return(true));
    // Simulate being in transition initially, but that transition completes just after the request.
    int get_state_count = 0;
    EXPECT_CALL(*g_mock_graph, getState).Times(AtLeast(1)).WillRepeatedly([&get_state_count]() {
        get_state_count++;
        if (get_state_count <= 2)
        {
            return GraphState::kInTransition;
        }
        return GraphState::kSuccess;
    });
    EXPECT_CALL(*g_mock_graph, startTransition(desired_target, RunTargetActivationSource::kStateManagerRequest))
        .Times(testing::Exactly(0));
    process_group_manager_->run();
}

TEST_F(ProcessGroupHandlerTest, TransitionToTheSameTargetIsIgnored)
{
    RecordProperty(
        "Description",
        "Verify that a request to the run target the graph is already in doesn't start a new transition");

    const IdentifierHash desired_target{"RunTarget"};
    PendingTransition pending_transition{desired_target, RunTargetActivationSource::kStateManagerRequest};
    ON_CALL(*g_mock_graph, setPendingState)
        .WillByDefault([&pending_transition](IdentifierHash new_state, RunTargetActivationSource source) {
            IdentifierHash old_state = pending_transition.run_target;
            pending_transition = {new_state, source};
            return old_state;
        });
    ON_CALL(*g_mock_graph, getPendingTransition).WillByDefault(Return(pending_transition));

    ON_CALL(*g_mock_graph, getRequestedRunTarget).WillByDefault(Return(desired_target));  // Already in target

    EXPECT_CALL(*g_mock_graph, getState).Times(AtLeast(1)).WillRepeatedly(Return(GraphState::kSuccess));
    EXPECT_CALL(*g_mock_graph, startTransition(desired_target, RunTargetActivationSource::kStateManagerRequest))
        .Times(testing::Exactly(0));
    process_group_manager_->run();
}

TEST_F(ProcessGroupHandlerTest, TransitionToTheSameTargetIsNotIgnored)
{
    RecordProperty(
        "Description",
        "Verify that a request to the run target the graph was in previously but has since reached kUndefinedState are "
        "not ignored");

    const IdentifierHash desired_target{"RunTarget"};
    PendingTransition pending_transition{desired_target, RunTargetActivationSource::kStateManagerRequest};
    GraphState graph_state = GraphState::kUndefinedState;
    ON_CALL(*g_mock_graph, setPendingState)
        .WillByDefault([&pending_transition](IdentifierHash new_state, RunTargetActivationSource source) {
            IdentifierHash old_state = pending_transition.run_target;
            pending_transition = {new_state, source};
            return old_state;
        });
    ON_CALL(*g_mock_graph, getPendingTransition).WillByDefault(Return(pending_transition));
    ON_CALL(*g_mock_graph, getRequestedRunTarget).WillByDefault(Return(desired_target));

    EXPECT_CALL(*g_mock_graph, getState).Times(AtLeast(1)).WillRepeatedly([&graph_state]() {
        return graph_state;
    });
    EXPECT_CALL(*g_mock_graph, startTransition(desired_target, RunTargetActivationSource::kStateManagerRequest))
        .WillOnce([&graph_state]() {
            graph_state = GraphState::kSuccess;
            return true;
        });
    process_group_manager_->run();
}

TEST_F(ProcessGroupHandlerTest, UndefinedStateCausesTransitionToFallback)
{
    RecordProperty(
        "Description",
        "Verify that, if the graph reaches an undefined state, a transition to the fallback state is started");

    PendingTransition pending_transition{};
    ON_CALL(*g_mock_graph, setPendingState)
        .WillByDefault([&pending_transition](IdentifierHash new_state, RunTargetActivationSource source) {
            IdentifierHash old_state = pending_transition.run_target;
            pending_transition = {new_state, source};
            return old_state;
        });
    ON_CALL(*g_mock_graph, getPendingTransition).WillByDefault(Return(pending_transition));

    EXPECT_CALL(*g_mock_graph, getState).WillRepeatedly(Return(GraphState::kUndefinedState));

    EXPECT_CALL(
        *g_mock_graph,
        startTransition(IdentifierHash{Graph::recovery_state_name}, RunTargetActivationSource::kRecoveryAction))
        .WillOnce(Return(true));
    process_group_manager_->run();
}

TEST_F(ProcessGroupHandlerTest, TransitionOutOfUndefinedState)
{
    RecordProperty(
        "Description",
        "Verify that we can transition to a new state from the undefined state e.g. after a cancellation");

    const IdentifierHash last_target{"TargetToCancel"};
    PendingTransition pending_transition{last_target, RunTargetActivationSource::kStateManagerRequest};
    GraphState graph_state = GraphState::kInTransition;
    const IdentifierHash desired_target{"RunTarget"};

    ON_CALL(*g_mock_graph, setPendingState)
        .WillByDefault([&pending_transition](IdentifierHash new_state, RunTargetActivationSource source) {
            IdentifierHash old_state = pending_transition.run_target;
            pending_transition = {new_state, source};
            return old_state;
        });
    ON_CALL(*g_mock_graph, getPendingTransition).WillByDefault(Return(pending_transition));
    ON_CALL(*g_mock_graph, isTransitioningToOff).WillByDefault(Return(true));
    ON_CALL(*g_mock_graph, getRequestedRunTarget).WillByDefault(Return(last_target));

    CompletionSlot<Result<void>> completion_slot{};
    auto request = SetRequestedRunTarget{desired_target, &completion_slot, true};
    ASSERT_TRUE(g_mock_process_monitor->event_queue_->push(request));
    EXPECT_CALL(*g_mock_graph, cancel).WillOnce([&graph_state]() {
        graph_state = GraphState::kUndefinedState;
    });

    EXPECT_CALL(*g_mock_graph, isValidRunTarget).WillOnce(Return(true));
    // Simulate:
    // 1. Being in transition initially
    // 2. That transition is cancelled and the cancellation finishes immediately.
    // 3. The next transition succeeds immediately
    EXPECT_CALL(*g_mock_graph, getState).Times(AtLeast(1)).WillRepeatedly([&graph_state]() {
        return graph_state;
    });

    EXPECT_CALL(*g_mock_graph, startTransition(desired_target, RunTargetActivationSource::kStateManagerRequest))
        .WillOnce([&graph_state]() {
            graph_state = GraphState::kSuccess;
            return true;
        });

    process_group_manager_->run();
}

class GetActiveRunTargetTest : public ProcessGroupManagerTest
{
  protected:
    void SetUp() override
    {
        ProcessGroupManagerTest::SetUp();

        ON_CALL(*g_mock_graph, getRequestedRunTarget).WillByDefault(Return(active_rt_));
    }

    const IdentifierHash active_rt_{"IAmActive"};
};

TEST_F(GetActiveRunTargetTest, InSuccess)
{
    RecordProperty("Description", "Verify that the correct state is returned by getActiveRunTarget()");

    EXPECT_CALL(*g_mock_graph, getState).WillRepeatedly(Return(GraphState::kSuccess));

    expectNormalStartup();
    EXPECT_TRUE(process_group_manager_->initialize());
    std::thread runner{[this]() {
        process_group_manager_->run();
    }};

    auto res = process_group_manager_->getActiveRunTarget();
    process_group_manager_->cancel();
    runner.join();
    ASSERT_TRUE(res.has_value());
    EXPECT_EQ(res.value(), active_rt_);
}

TEST_F(GetActiveRunTargetTest, InRecovery)
{
    RecordProperty(
        "Description", "Verify that the correct state is returned by getActiveRunTarget(), even during recovery");
    EXPECT_CALL(*g_mock_graph, getState).WillRepeatedly(Return(GraphState::kComponentRecovery));

    expectNormalStartup();
    EXPECT_TRUE(process_group_manager_->initialize());
    std::thread runner{[this]() {
        process_group_manager_->run();
    }};

    auto res = process_group_manager_->getActiveRunTarget();
    process_group_manager_->cancel();
    runner.join();
    ASSERT_TRUE(res.has_value());
    EXPECT_EQ(res.value(), active_rt_);
}

TEST_F(GetActiveRunTargetTest, InAborting)
{
    RecordProperty(
        "Description",
        "Verify that getActiveRunTarget() returns an error if a transition is currently being cancelled");
    GraphState graph_state = GraphState::kAborting;
    EXPECT_CALL(*g_mock_graph, getState).WillRepeatedly([&graph_state]() {
        return graph_state;
    });

    expectNormalStartup();
    EXPECT_TRUE(process_group_manager_->initialize());
    std::thread runner{[this]() {
        process_group_manager_->run();
    }};

    auto res = process_group_manager_->getActiveRunTarget();
    process_group_manager_->cancel();
    graph_state = GraphState::kSuccess;
    runner.join();
    EXPECT_FALSE(res.has_value());
    EXPECT_EQ(res.error(), ExecErrc::kActivationInProgress);
}

TEST_F(GetActiveRunTargetTest, QueueFull)
{
    RecordProperty("Description", "Verify that getActiveRunTarget() returns an error if pushing to the queue fails");
    EXPECT_CALL(*g_mock_graph, getState).WillRepeatedly(Return(GraphState::kComponentRecovery));

    expectNormalStartup();
    EXPECT_TRUE(process_group_manager_->initialize());

    for (int i = 0; i < 10; i++)
    {
        static_cast<void>(g_mock_process_monitor->event_queue_->push(GetActiveRunTarget{}));
    }

    auto res = process_group_manager_->getActiveRunTarget();
    EXPECT_FALSE(res.has_value());
}

TEST_F(GetActiveRunTargetTest, Uninitialized)
{
    RecordProperty("Description", "Verify that getActiveRunTarget() returns an error if uninitialized");

    auto res = process_group_manager_->getActiveRunTarget();
    EXPECT_FALSE(res.has_value());
}

class SetRequestedRunTargetTest : public ProcessGroupManagerTest
{
  protected:
    const IdentifierHash run_target_{"Requested"};

    void SetUp() override
    {
        ProcessGroupManagerTest::SetUp();
        ON_CALL(*g_mock_graph, isValidRunTarget).WillByDefault(Return(true));
    }
};

TEST_F(SetRequestedRunTargetTest, QueueFullForRequest)
{
    RecordProperty("Description", "Verify that setRequestedRunTarget() returns an error if pushing to the queue fails");
    EXPECT_CALL(*g_mock_graph, getState).WillRepeatedly(Return(GraphState::kComponentRecovery));

    expectNormalStartup();
    EXPECT_TRUE(process_group_manager_->initialize());

    for (int i = 0; i < 10; i++)
    {
        static_cast<void>(g_mock_process_monitor->event_queue_->push(GetActiveRunTarget{}));
    }

    auto res = process_group_manager_->setRequestedRunTarget(run_target_, false);
    EXPECT_FALSE(res.has_value());
}

TEST_F(SetRequestedRunTargetTest, Uninitialized)
{
    RecordProperty("Description", "Verify that setRequestedRunTarget() returns an error if uninitialized");

    auto res = process_group_manager_->setRequestedRunTarget(run_target_, false);
    EXPECT_FALSE(res.has_value());
}

TEST_F(SetRequestedRunTargetTest, QueueFailsWhenQueueFull)
{
    RecordProperty(
        "Description",
        "Verify that setRequestedRunTarget() returns an error if a transition is in progress and the queue is full");
    // Normally this would be kInTransition, but we use Success here so we can inject a full queue during the
    // "isActivationBusy()" check
    EXPECT_CALL(*g_mock_graph, getState).WillRepeatedly(Return(GraphState::kSuccess));

    expectNormalStartup();
    EXPECT_TRUE(process_group_manager_->initialize());

    EXPECT_CALL(*watchdog_, serviceWatchdog).WillOnce([this]() {
        process_group_manager_->cancel();
    });
    PendingTransition pending_transition{IdentifierHash{"Something"}, RunTargetActivationSource::kStateManagerRequest};
    EXPECT_CALL(*g_mock_graph, getPendingTransition).WillOnce([this, &pending_transition]() {
        for (int i = 0; i < 10; i++)
        {
            static_cast<void>(g_mock_process_monitor->event_queue_->push(GetActiveRunTarget{}));
        }
        return pending_transition;
    });

    std::thread runner{[this]() {
        process_group_manager_->run();
    }};

    auto res = process_group_manager_->setRequestedRunTarget(run_target_, false);

    runner.join();
    ASSERT_FALSE(res.has_value());
    EXPECT_EQ(res.error(), ExecErrc::kRequestQueueIsFull);
}

class RegisterCallbackTest : public ProcessGroupManagerTest
{
  public:
    inline static void callback(IdentifierHash, RunTargetActivationSource)
    {
    }
};

TEST_F(RegisterCallbackTest, CallbackIsRegistered)
{
    EXPECT_CALL(*g_mock_graph, registerActiveRunTargetCallback);
    process_group_manager_->registerActiveRunTargetCallback(&this->callback);
}

}  // namespace
}  // namespace score::mw::lifecycle::internal
