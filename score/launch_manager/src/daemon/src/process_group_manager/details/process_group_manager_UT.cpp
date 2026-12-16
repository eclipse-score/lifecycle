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
#include "score/mw/launch_manager/process_group_manager/details/component_event_queue.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/mock_iprocess.hpp"
#include "score/mw/launch_manager/recovery_client/mock_recovery_client.h"
#include "score/mw/launch_manager/signal_handler/signal_handler.hpp"
#include "score/mw/launch_manager/watchdog/mock_critical_error.hpp"
#include "score/mw/launch_manager/watchdog/mock_iwatchdog.hpp"
#include "score/os/mocklib/sys_wait_mock.h"
#include "score/os/utils/mocklib/signalmock.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <sched.h>
#include <unistd.h>
#include <signal.h>
#include <array>
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <future>
#include <memory>
#include <mutex>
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
using namespace watchdog;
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
        EXPECT_CALL(*watchdog_, init()).WillOnce(Return(true));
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

        auto watchdog = std::make_unique<StrictMock<MockWatchdog>>();
        watchdog_ = watchdog.get();

        // A reporting component waits on and posts to the semaphore, so it must be initialised.
        ASSERT_EQ(sync_->send_sync_.init(0U, false), osal::OsalReturnType::kSuccess);

        // Do not use the real waitpid() call, as tsan may also use fork
        ON_CALL(*sys_wait_mock_, waitpid(_, _, _))
            .WillByDefault(Return(score::cpp::unexpected(score::os::Error::createFromErrno(ECHILD))));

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
            config.takeGraph(),
            std::move(alive_monitor),
            std::move(recovery_client),
            std::move(watchdog),
            std::move(process_interface));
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
    /// @brief Replaces SysWait::instance() while it is registered, so it must outlive the ProcessGroupManager.
    score::os::MockGuard<NiceMock<score::os::SysWaitMock>> sys_wait_mock_;
    MockAliveMonitor* alive_monitor_{};
    MockRecoveryClient* recovery_client_{};
    IRecoveryClient::RecoveryRequestCallback recovery_callback_{};
    MockWatchdog* watchdog_{};
    osal::MockIProcess* process_interface_{};
    NiceMock<MockSupervisionFactory> factory_{};
    std::unique_ptr<ProcessGroupManager> process_group_manager_;
};

TEST_F(ProcessGroupManagerWatchdogTest, GivenMinimalConfig_ExpectWatchdogMethodsCalledInSequence_WhenInitializeCalled)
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

TEST_F(ProcessGroupManagerWatchdogTest, GivenMinimalConfig_ExpectWatchdogServicePerCycle_WhenRunCalled)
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
    auto run_result = process_group_manager_->run();

    // Then
    EXPECT_TRUE(run_result);
}

/// @brief Source of the shutdown request in ProcessGroupManagerShutdownRequestTest.
enum class ShutdownTrigger : std::uint8_t
{
    kSignal,
    kCancel,
};

class ProcessGroupManagerShutdownRequestTest : public ProcessGroupManagerWatchdogTest,
                                               public WithParamInterface<ShutdownTrigger>
{
};

TEST_P(ProcessGroupManagerShutdownRequestTest, GivenRunning_ExpectRunReturns_WhenShutdownRequested)
{
    RecordProperty("Description", "A handled signal and a call to cancel() end run() the same way.");

    // Given
    using SigResult = score::cpp::expected<std::int32_t, score::os::Error>;
    // SigWait() returns SIGTERM once the signal is raised, by the test or by SendSelfSigterm() on destruction.
    std::promise<void> signal_raised;
    const auto signal_raised_future = signal_raised.get_future().share();
    std::once_flag raise_once;
    const auto raise_signal = [&signal_raised, &raise_once]() {
        std::call_once(raise_once, [&signal_raised]() {
            signal_raised.set_value();
        });
    };
    auto signal = std::make_unique<NiceMock<score::os::SignalMock>>();
    ON_CALL(*signal, SigEmptySet(_)).WillByDefault(Return(SigResult{0}));
    ON_CALL(*signal, SigAddSet(_, _)).WillByDefault(Return(SigResult{0}));
    ON_CALL(*signal, SigWait(_, _)).WillByDefault([signal_raised_future](const sigset_t&, std::int32_t& received) {
        signal_raised_future.wait();
        received = SIGTERM;
        return SigResult{0};
    });
    ON_CALL(*signal, SendSelfSigterm()).WillByDefault([&raise_signal]() {
        raise_signal();
        return SigResult{0};
    });

    // Expected
    expectNormalStartup();
    EXPECT_CALL(*watchdog_, serviceWatchdog()).Times(AtLeast(1)).WillRepeatedly([this, &raise_signal]() {
        if (GetParam() == ShutdownTrigger::kSignal)
        {
            raise_signal();
        }
        else
        {
            process_group_manager_->cancel();
        }
    });
    // Both triggers run the same shutdown sequence, which stops the component once.
    EXPECT_CALL(*process_interface_, requestTermination(kMockPid)).Times(1);
    EXPECT_CALL(*watchdog_, deinit()).Times(1);
    EXPECT_CALL(*alive_monitor_, stopMonitoring()).Times(1);

    // When
    ASSERT_TRUE(process_group_manager_->initialize());
    std::atomic<std::uint32_t> signal_shutdown_requests{0U};
    bool run_result{false};
    {
        const SignalHandler signal_handler{
            [this, &signal_shutdown_requests]() {
                ++signal_shutdown_requests;
                process_group_manager_->cancel();
            },
            std::move(signal)};
        run_result = process_group_manager_->run();
    }

    // Then
    EXPECT_TRUE(run_result);
    EXPECT_EQ(signal_shutdown_requests.load(), (GetParam() == ShutdownTrigger::kSignal) ? 1U : 0U);
}

INSTANTIATE_TEST_SUITE_P(
    ShutdownTriggers,
    ProcessGroupManagerShutdownRequestTest,
    Values(ShutdownTrigger::kSignal, ShutdownTrigger::kCancel));

TEST_F(ProcessGroupManagerWatchdogTest, GivenComponentSlowToTerminate_ExpectWatchdogServiced_WhileShuttingDown)
{
    RecordProperty(
        "Description",
        "The watchdog is serviced while run() waits for the transition to the Off Run Target, which may take much "
        "longer than a main loop cycle.");

    // Given
    // The process never reports its termination, so the shutdown waits for the shutdown timeout of the component.
    std::atomic<bool> process_started{false};
    std::atomic<bool> termination_requested{false};
    std::atomic<std::uint32_t> services_while_shutting_down{0U};
    ON_CALL(*process_interface_, startProcess)
        .WillByDefault([this, &process_started](auto& pid, auto& sync, auto&&...) {
            pid = kMockPid;
            sync = sync_;
            process_started = true;
            return osal::OsalReturnType::kSuccess;
        });
    ON_CALL(*process_interface_, requestTermination).WillByDefault([&termination_requested](auto&&...) {
        termination_requested = true;
        return osal::OsalReturnType::kSuccess;
    });

    // Expected
    expectNormalStartup();
    EXPECT_CALL(*watchdog_, serviceWatchdog()).WillRepeatedly([&]() {
        if (termination_requested)
        {
            ++services_while_shutting_down;
        }
        else if (process_started)
        {
            // Leave the main loop, so that the shutdown begins.
            process_group_manager_->cancel();
        }
    });
    EXPECT_CALL(*watchdog_, deinit()).Times(1);
    EXPECT_CALL(*alive_monitor_, stopMonitoring()).Times(1);

    // When
    ASSERT_TRUE(process_group_manager_->initialize());
    const auto run_result = process_group_manager_->run();

    // Then
    EXPECT_TRUE(run_result);
    EXPECT_TRUE(termination_requested);
    // The shutdown takes at least the shutdown timeout of the component (500 ms) and the wait services the watchdog
    // about every 10 ms. Only a few services are required, to stay robust against slow test machines.
    EXPECT_GE(services_while_shutting_down.load(), 10U);
}

/// @brief Tests in which the Launch Manager terminates. gtest runs test suites ending in "DeathTest" first.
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
            ProcessGroupManagerWatchdogTest::SetUp();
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

TEST_F(
    ProcessGroupManagerWatchdogDeathTest,
    GivenShutdownRequested_ExpectCriticalError_WhenRecoveryClientOverflowsDuringRunCall)
{
    // Given
    // One more than the component event queue can hold (makeMinimalConfig has a single component)
    constexpr std::size_t kNumRecoveryRequests = ComponentEventQueue::capacityFor(1U) + 1U;

    // Expected
    // The overflow is reported although a shutdown was requested: events lost in the overflow, e.g. the result of a
    // job, can keep the shutdown from completing.
    EXPECT_DEATH(
        {
            ProcessGroupManagerWatchdogTest::SetUp();
            expectNormalStartup();
            MockCriticalError critical_error;
            EXPECT_CALL(critical_error, onCriticalError(CriticalErrorType::kQueueOverflow, _));
            EXPECT_CALL(*watchdog_, serviceWatchdog()).Times(AnyNumber());

            // When
            static_cast<void>(process_group_manager_->initialize());
            for (std::size_t i = 0U; i < kNumRecoveryRequests; ++i)
            {
                recovery_callback_(IdentifierHash{"comp_a"}, std::chrono::nanoseconds{0});
            }
            process_group_manager_->cancel();

            static_cast<void>(process_group_manager_->run());
        },
        "onCriticalError\\(QueueOverflow\\)");
}

TEST_F(ProcessGroupManagerWatchdogTest, GivenWatchdogInitFails_ExpectInitializeFails)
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

TEST_F(ProcessGroupManagerWatchdogTest, GivenMinimalConfig_ExpectWatchdogDeinitialized_WhenDeinitializeCalled)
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
    EXPECT_CALL(*watchdog_, serviceWatchdog()).Times(AtLeast(1));
    EXPECT_CALL(*watchdog_, deinit()).Times(1);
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
    ASSERT_FALSE(active_result.has_value());
    EXPECT_EQ(active_result.error(), ExecErrc::kActivationInProgress);

    auto set_result = process_group_manager_->setRequestedRunTarget(IdentifierHash{"InvalidTarget"}, false);
    ASSERT_FALSE(set_result.has_value());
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
    ASSERT_FALSE(set_result.has_value());
    EXPECT_EQ(set_result.error(), ExecErrc::kShuttingDown);

    auto active_result = process_group_manager_->getActiveRunTarget();
    ASSERT_FALSE(active_result.has_value());
    EXPECT_EQ(active_result.error(), ExecErrc::kShuttingDown);
}

TEST_F(ProcessGroupManagerReportingTest, RequestShutdownEndsRunLikeSigterm)
{
    RecordProperty(
        "Description",
        "Verify that requestShutdown(), also when repeated, ends run() successfully like SIGTERM, and that "
        "requests afterwards return kShuttingDown.");
    expectNormalStartup();
    EXPECT_CALL(*watchdog_, serviceWatchdog()).Times(AnyNumber());
    EXPECT_CALL(*watchdog_, deinit()).Times(1);
    EXPECT_CALL(*alive_monitor_, stopMonitoring()).Times(1);

    std::promise<void> release_running;
    auto release_future = release_running.get_future().share();
    ON_CALL(*process_interface_, waitForkRunning).WillByDefault([release_future](auto&&...) {
        release_future.wait();
        return osal::OsalReturnType::kSuccess;
    });

    ASSERT_TRUE(process_group_manager_->initialize());

    bool run_result{false};
    std::thread run_thread([this, &run_result]() {
        run_result = process_group_manager_->run();
    });

    release_running.set_value();
    IRunTargetControl& run_target_control = *process_group_manager_;
    EXPECT_TRUE(run_target_control.requestShutdown().has_value());
    EXPECT_TRUE(run_target_control.requestShutdown().has_value());
    run_thread.join();

    EXPECT_TRUE(run_result);

    auto set_result = process_group_manager_->setRequestedRunTarget(IdentifierHash{"Startup"}, false);
    ASSERT_FALSE(set_result.has_value());
    EXPECT_EQ(set_result.error(), ExecErrc::kShuttingDown);
}

TEST_F(ProcessGroupManagerReportingTest, ShutdownRequestsAfterFastShutdownRequestAreRejected)
{
    RecordProperty(
        "Description",
        "Verify that only the first shutdown request counts: after a fast shutdown request, further fast and regular "
        "shutdown requests return kShuttingDown.");
    expectNormalStartup();
    EXPECT_CALL(*watchdog_, deinit()).Times(1);
    EXPECT_CALL(*alive_monitor_, stopMonitoring()).Times(1);
    ASSERT_TRUE(process_group_manager_->initialize());

    EXPECT_TRUE(process_group_manager_->requestFastShutdown().has_value());

    const auto fast_again = process_group_manager_->requestFastShutdown();
    ASSERT_FALSE(fast_again.has_value());
    EXPECT_EQ(fast_again.error(), ExecErrc::kShuttingDown);

    const auto regular = process_group_manager_->requestShutdown();
    ASSERT_FALSE(regular.has_value());
    EXPECT_EQ(regular.error(), ExecErrc::kShuttingDown);
}

TEST_F(ProcessGroupManagerReportingTest, FastShutdownRequestAfterShutdownRequestIsRejected)
{
    RecordProperty(
        "Description",
        "Verify that a fast shutdown request after a regular shutdown request returns kShuttingDown, while a "
        "repeated regular request still succeeds without effect.");
    expectNormalStartup();
    EXPECT_CALL(*watchdog_, deinit()).Times(1);
    EXPECT_CALL(*alive_monitor_, stopMonitoring()).Times(1);
    ASSERT_TRUE(process_group_manager_->initialize());

    EXPECT_TRUE(process_group_manager_->requestShutdown().has_value());

    const auto fast = process_group_manager_->requestFastShutdown();
    ASSERT_FALSE(fast.has_value());
    EXPECT_EQ(fast.error(), ExecErrc::kShuttingDown);

    EXPECT_TRUE(process_group_manager_->requestShutdown().has_value());
}

TEST_F(ProcessGroupManagerReportingTest, FastShutdownEndsRunWithoutStoppingAnyProcess)
{
    RecordProperty(
        "Description",
        "Verify that requestFastShutdown() ends run() successfully without stopping any process: no process is "
        "terminated or killed, and requests afterwards return kShuttingDown.");
    expectNormalStartup();
    EXPECT_CALL(*watchdog_, serviceWatchdog()).Times(AnyNumber());
    EXPECT_CALL(*watchdog_, deinit()).Times(1);
    EXPECT_CALL(*alive_monitor_, stopMonitoring()).Times(1);
    EXPECT_CALL(*process_interface_, requestTermination(_)).Times(0);
    EXPECT_CALL(*process_interface_, forceTermination(_)).Times(0);

    ASSERT_TRUE(process_group_manager_->initialize());

    // The main loop reports the activation of "Startup", so the process is running once this is set.
    std::promise<void> startup_active;
    process_group_manager_->registerActiveRunTargetCallback(
        [&startup_active](IdentifierHash run_target, RunTargetActivationSource) {
            if (run_target == IdentifierHash{"Startup"})
            {
                startup_active.set_value();
            }
        });

    bool run_result{false};
    std::thread run_thread([this, &run_result]() {
        run_result = process_group_manager_->run();
    });

    startup_active.get_future().wait();
    EXPECT_TRUE(process_group_manager_->requestFastShutdown().has_value());
    const auto set_result = process_group_manager_->setRequestedRunTarget(IdentifierHash{"Startup"}, false);
    run_thread.join();

    EXPECT_TRUE(run_result);
    ASSERT_FALSE(set_result.has_value());
    EXPECT_EQ(set_result.error(), ExecErrc::kShuttingDown);
}

TEST_F(ProcessGroupManagerReportingTest, FastShutdownDuringActivationLeavesTheStartingProcessRunning)
{
    RecordProperty(
        "Description",
        "Verify that a fast shutdown while a process waits for its ready condition cancels the activation, ends "
        "run() successfully and leaves that process running: it is neither terminated nor killed.");
    expectNormalStartup();
    EXPECT_CALL(*watchdog_, serviceWatchdog()).Times(AnyNumber());
    EXPECT_CALL(*watchdog_, deinit()).Times(1);
    EXPECT_CALL(*alive_monitor_, stopMonitoring()).Times(1);
    EXPECT_CALL(*process_interface_, requestTermination(_)).Times(0);
    EXPECT_CALL(*process_interface_, forceTermination(_)).Times(0);

    // The process never reports running. Like the real launcher, the wait ends when the cancellation of the
    // activation posts to the semaphore, and then it fails.
    std::promise<void> waiting_for_running;
    ON_CALL(*process_interface_, waitForkRunning)
        .WillByDefault([&waiting_for_running](osal::IpcCommsP sync, std::chrono::milliseconds) {
            waiting_for_running.set_value();
            static_cast<void>(sync->send_sync_.wait());
            return osal::OsalReturnType::kFail;
        });

    ASSERT_TRUE(process_group_manager_->initialize());

    bool run_result{false};
    std::thread run_thread([this, &run_result]() {
        run_result = process_group_manager_->run();
    });

    waiting_for_running.get_future().wait();
    EXPECT_TRUE(process_group_manager_->requestFastShutdown().has_value());
    run_thread.join();

    EXPECT_TRUE(run_result);
}

}  // namespace
}  // namespace score::mw::lifecycle::internal
