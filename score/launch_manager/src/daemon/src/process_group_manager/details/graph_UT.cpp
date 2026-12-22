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
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "score/mw/launch_manager/alive_monitor/mock_alive_supervision_handle.hpp"
#include "score/mw/launch_manager/alive_monitor/mock_supervision_factory.hpp"
#include "score/mw/launch_manager/configuration/config.hpp"
#include "score/mw/launch_manager/osal/ipc_comms.hpp"
#include "score/mw/launch_manager/osal/mock_ifile_waiter.hpp"
#include "score/mw/launch_manager/process_group_manager/details/graph.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/mock_iprocess.hpp"
#include "score/mw/launch_manager/watchdog/mock_critical_error.hpp"

namespace score::mw::lifecycle::internal
{

using namespace testing;
using namespace configuration;
using namespace std::chrono_literals;

/// @brief Pid of every process started by the tests.
constexpr osal::ProcessID kPid = 100;

class MockProcessMap : public SafeProcessMapInserter
{
  public:
    MOCK_METHOD(
        SafeProcessMapInsertResult,
        insertIfNotTerminated,
        (osal::ProcessID key, IComponent* object),
        (override));
};

class GraphTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "interface-test");
        RecordProperty("DerivationTechnique", "equivalence-classes");

        ON_CALL(mock_alive_supervision_handle_, activateSupervision).WillByDefault(Return(true));
        ON_CALL(mock_alive_supervision_handle_, deactivateSupervision).WillByDefault(Return(true));

        // A reporting component waits on and posts to the semaphore, so it must be initialised.
        ASSERT_EQ(sync_->send_sync_.init(0U, false), osal::OsalReturnType::kSuccess);

        SetConfig();

        // The Graph builds its nodes from the configuration, so it can only be created once the
        // (fixture-specific) config is in place.
        graph_ = std::make_unique<Graph>(
            10U,
            graph_config_,
            job_queue_,
            ProcessHandling{&process_interface_, mock_process_map_, &file_waiter_, mock_factory_});
    }

    void TearDown() override
    {
        // The components share the semaphore, so they are destroyed before it is deinitialised.
        graph_.reset();
        static_cast<void>(sync_->send_sync_.deinit());
    }

    virtual void SetConfig()
    {
        auto procs = generateProcessComponents(1);
        auto rts = generateRunTargets(1);
        rts[1].depends_on = {procs[0].name};
        auto config = ConfigBuilder{}
                          .setComponents(std::move(procs))
                          .setRunTargets(std::move(rts))
                          .setInitialRunTarget("Startup")
                          .setFallbackRunTarget(std::move(fallback_))
                          .build();

        graph_config_ = config.takeGraph();
    }

    std::vector<ComponentConfig> generateProcessComponents(int count)
    {
        std::vector<ComponentConfig> components{};
        for (int i = 0; i < count; i++)
        {
            ComponentConfig config{};
            config.name = process_name(i);
            // A Component requires a ready condition to decide when an activation is complete.
            config.component_properties.ready_condition = ReadyCondition{configuration::ProcessState::Running};
            // The termination of a stopped process is reported asynchronously, see executeJobSuccessfully().
            // Without a shutdown timeout the component would not wait for it and stop the process forcefully.
            config.deployment_config.shutdown_timeout_ms = 1000U;
            components.push_back(std::move(config));
        }
        return components;
    }

    std::vector<RunTargetConfig> generateRunTargets(int count)
    {
        std::vector<RunTargetConfig> rts{};
        rts.push_back(startup_);
        for (int i = 0; i < count; i++)
        {
            RunTargetConfig config{};
            config.name = run_target_name(i);
            rts.push_back(std::move(config));
        }
        rts.push_back(off_);
        return rts;
    }

    std::string process_name(int index)
    {
        return "test_process_" + std::to_string(index);
    }

    std::string run_target_name(int index)
    {
        return "RunTarget" + std::to_string(index);
    }

    void executeJobSuccessfully(const ComponentTask& job)
    {
        IComponent::RequestResult res;
        if (job.type == ComponentTaskType::kActivate)
        {
            EXPECT_CALL(process_interface_, startProcess)
                .WillOnce(
                    DoAll(SetArgReferee<0>(kPid), SetArgReferee<1>(sync_), Return(osal::OsalReturnType::kSuccess)));
            EXPECT_CALL(*mock_process_map_, insertIfNotTerminated)
                .WillOnce(Return(SafeProcessMapInsertResult{SafeProcessMapReturnType::kInserted}));
            res = job.component.get().activate(job.stop_token);
        }
        else if (job.type == ComponentTaskType::kDeactivate)
        {
            // The termination is reported from another thread, like the OsHandler does. The component holds its
            // state lock while it requests the termination, so reporting it synchronously would deadlock.
            std::future<void> termination{};
            EXPECT_CALL(process_interface_, requestTermination)
                .WillOnce(DoAll(
                    InvokeWithoutArgs([job, &termination] {
                        termination = std::async(std::launch::async, [job] {
                            static_cast<void>(
                                job.component.get().tryHandleTermination(ProcessHandle{kPid, nullptr}, 0));
                        });
                    }),
                    Return(osal::OsalReturnType::kSuccess)));
            res = job.component.get().deactivate(job.stop_token);
            termination.wait();
        }

        ASSERT_EQ(res, IComponent::RequestResult::kSuccess);
    }

    void failActivationJob(const ComponentTask& job)
    {
        EXPECT_CALL(process_interface_, startProcess).WillOnce(Return(osal::OsalReturnType::kFail));
        const auto res = job.component.get().activate(job.stop_token);

        ASSERT_EQ(res, IComponent::RequestResult::kFailure);
    }

    /// @brief Execute a Run Target activation that activates or deactivates a single node
    void completeTransition(IdentifierHash target)
    {
        graph_->startTransition(target);

        while (true)
        {
            const auto job = job_queue_->pop(1ms);
            if (!job.has_value())
            {
                break;
            }
            executeJobSuccessfully(job->value());
            if (job->value().type == ComponentTaskType::kActivate)
            {
                activated_components_.push_back(&job->value().component.get());
                graph_->handleComponentEvent(ActivationSuccessful{job->value().component.get().getIdentifier()});
            }
            else
            {
                graph_->handleComponentEvent(DeactivationComplete{job->value().component.get().getIdentifier()});
            }
        }

        ASSERT_EQ(graph_->getState(), GraphState::kSuccess);
        ASSERT_EQ(graph_->getRequestedRunTarget(), target);
    }

    /// @return The component activated by completeTransition() with the given identifier, or nullptr.
    IComponent* findActivatedComponent(IdentifierHash id) const
    {
        const auto it = std::find_if(activated_components_.begin(), activated_components_.end(), [id](const auto* c) {
            return c->getIdentifier() == id;
        });
        return it == activated_components_.end() ? nullptr : *it;
    }

    /// @brief Shared memory of a started process. The launcher is mocked, so only the semaphore is used.
    alignas(osal::IpcCommsSync) std::array<std::byte, sizeof(osal::IpcCommsSync)> sync_buffer_{};
    const osal::IpcCommsP sync_{reinterpret_cast<osal::IpcCommsSync*>(sync_buffer_.data()), [](osal::IpcCommsSync*) {
                                }};
    std::vector<IComponent*> activated_components_{};
    GraphConfig graph_config_{};
    std::shared_ptr<WorkerQueue> job_queue_ = std::make_shared<WorkerQueue>();
    StrictMock<osal::MockIProcess> process_interface_{};
    StrictMock<osal::MockIFileWaiter> file_waiter_{};
    std::shared_ptr<MockProcessMap> mock_process_map_ = std::make_shared<MockProcessMap>();
    NiceMock<MockAliveSupervisionHandle> mock_alive_supervision_handle_{};
    MockSupervisionFactory mock_factory_{};
    std::unique_ptr<Graph> graph_{};

    RunTargetConfig startup_ = {"Startup", {}, 500, {}};
    RunTargetConfig off_ = {"Off", {}, 500, {}};
    FallbackRunTargetConfig fallback_ = {
        {},
        500,
    };
};

class GraphOrdinaryTransitionTest : public GraphTest
{
  protected:
    void SetConfig() override
    {
        auto procs = generateProcessComponents(2);
        auto rts = generateRunTargets(2);
        rts[1].depends_on = {procs[0].name};
        rts[2].depends_on = {procs[1].name};
        auto config = ConfigBuilder{}
                          .setComponents(std::move(procs))
                          .setRunTargets(std::move(rts))
                          .setInitialRunTarget("Startup")
                          .setFallbackRunTarget(std::move(fallback_))
                          .build();

        graph_config_ = config.takeGraph();
    }
};

TEST_F(GraphOrdinaryTransitionTest, correctJobDetails)
{
    RecordProperty("Description", "Test that, in a simple transition, the correct job information is passed");

    const auto target = IdentifierHash{run_target_name(1)};

    graph_->startTransition(target);

    const auto job = job_queue_->pop();
    ASSERT_TRUE(job->has_value()) << "startTransition didn't push anything to the queue";
    EXPECT_EQ(job->value().type, ComponentTaskType::kActivate);
    EXPECT_EQ(job->value().component.get().getIdentifier(), IdentifierHash{process_name(1)});
}

TEST_F(GraphOrdinaryTransitionTest, simpleActivationTransition)
{
    RecordProperty(
        "Description", "Test that a simple transition activates the expected Run Target and process successfully");

    const auto target = IdentifierHash{run_target_name(0)};

    graph_->startTransition(target);

    const auto job = job_queue_->pop();
    executeJobSuccessfully(job->value());
    graph_->handleComponentEvent(ActivationSuccessful{IdentifierHash{process_name(0)}});

    ASSERT_EQ(graph_->getState(), GraphState::kSuccess);
    EXPECT_EQ(graph_->getRequestedRunTarget(), target);
}

TEST_F(GraphOrdinaryTransitionTest, simpleDeactivationTransition)
{
    RecordProperty(
        "Description", "Test that a simple transition deactivates the expected Run Target and process successfully");

    completeTransition(IdentifierHash{run_target_name(0)});

    const auto target = IdentifierHash{off_.name};
    graph_->startTransition(target);

    const auto job = job_queue_->pop();
    executeJobSuccessfully(job->value());
    graph_->handleComponentEvent(DeactivationComplete{IdentifierHash{process_name(0)}});

    ASSERT_EQ(graph_->getState(), GraphState::kSuccess);
    EXPECT_EQ(graph_->getRequestedRunTarget(), target);
}

TEST_F(GraphOrdinaryTransitionTest, GivenGetActiveRunTargetEvent_WhenHandleComponentEventCalled_ThenAssert)
{
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "Given a GetActiveRunTarget event. "
        "When the event is passed to handleComponentEvent(). "
        "Then the program asserts in debug builds, and does not assert in release builds.");

    // Given
    CompletionSlot<Result<IdentifierHash>> slot;
    auto event = GetActiveRunTarget{&slot};

#ifndef NDEBUG
    // When
    EXPECT_DEATH({ graph_->handleComponentEvent(event); }, "Assertion failed");
#else
    graph_->handleComponentEvent(event);
#endif  // NDEBUG
}

TEST_F(GraphOrdinaryTransitionTest, GivenSetRequestedRunTargetEvent_WhenHandleComponentEventCalled_ThenAssert)
{
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "Given a SetRequestedRunTarget event. "
        "When the event is passed to handleComponentEvent(). "
        "Then the program asserts in debug builds, and does not assert in release builds.");

    // Given
    CompletionSlot<Result<void>> slot;
    auto event = SetRequestedRunTarget{IdentifierHash{run_target_name(0)}, &slot};

#ifndef NDEBUG
    // When
    EXPECT_DEATH({ graph_->handleComponentEvent(event); }, "Assertion failed");
#else
    graph_->handleComponentEvent(event);
#endif  // NDEBUG
}

TEST_F(GraphOrdinaryTransitionTest, GivenGetActiveRunTargetEvent_WhenUnblockComponentEventCalled_ThenSlotIsCompleted)
{
    RecordProperty("DerivationTechnique", "explorative-testing");
    RecordProperty(
        "Description",
        "Given a GetActiveRunTarget event. "
        "When the event is passed to unblockComponentEvent(). "
        "Then the slot is completed with an error. "
        "And the wait() does not block.");

    // Given
    constexpr auto COMPLETION_REASON = ExecErrc::kFailed;
    CompletionSlot<Result<IdentifierHash>> slot;
    auto event = GetActiveRunTarget{&slot};

    // When
    graph_->unblockComponentEvent(event, COMPLETION_REASON);

    // Then
    auto completion = slot.wait();
    ASSERT_FALSE(completion.has_value());
    EXPECT_EQ(completion.error(), COMPLETION_REASON);
}

TEST_F(GraphOrdinaryTransitionTest, GivenSetRequestedRunTarget_WhenUnblockComponentEventCalled_ThenSlotIsCompleted)
{
    RecordProperty("DerivationTechnique", "explorative-testing");
    RecordProperty(
        "Description",
        "Given a SetRequestedRunTarget event. "
        "When the event is passed to unblockComponentEvent(). "
        "Then the slot is completed with an error. "
        "And the wait() does not block.");

    // Given
    constexpr auto COMPLETION_REASON = ExecErrc::kFailed;
    CompletionSlot<Result<void>> slot;
    auto event = SetRequestedRunTarget{IdentifierHash{run_target_name(0)}, &slot};

    // When
    graph_->unblockComponentEvent(event, COMPLETION_REASON);

    // Then
    auto completion = slot.wait();
    ASSERT_FALSE(completion.has_value());
    EXPECT_EQ(completion.error(), COMPLETION_REASON);
}

TEST_F(
    GraphOrdinaryTransitionTest,
    GivenGetActiveRunTargetWithNullSlotEvent_WhenUnblockComponentEventCalled_ThenNullCheck)
{
    RecordProperty("DerivationTechnique", "explorative-testing");
    RecordProperty(
        "Description",
        "Given a GetActiveRunTarget event with a nullptr completion slot. "
        "When the event is passed to unblockComponentEvent(). "
        "Then the nullptr slot is detected. "
        "And no nullptr dereference occurs.");

    // Given
    constexpr auto COMPLETION_REASON = ExecErrc::kFailed;
    auto event = GetActiveRunTarget{nullptr};

    // When, Then
    graph_->unblockComponentEvent(event, COMPLETION_REASON);
}

TEST_F(
    GraphOrdinaryTransitionTest,
    GivenSetRequestedRunTargetWithNullSlot_WhenUnblockComponentEventCalled_ThenNullCheck)
{
    RecordProperty("DerivationTechnique", "explorative-testing");
    RecordProperty(
        "Description",
        "Given a SetRequestedRunTarget event with a nullptr completion slot. "
        "When the event is passed to unblockComponentEvent(). "
        "Then the nullptr slot is detected. "
        "And no nullptr dereference occurs.");

    // Given
    constexpr auto COMPLETION_REASON = ExecErrc::kFailed;
    auto event = SetRequestedRunTarget{IdentifierHash{run_target_name(0)}, nullptr};

    // When, Then
    graph_->unblockComponentEvent(event, COMPLETION_REASON);
}

TEST_F(GraphOrdinaryTransitionTest, GivenInvalidEvent_WhenUnblockComponentEventCalled_ThenAssert)
{
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "Given a ActivationSuccessful event (which is not handled by unblockComponentEvent). "
        "When the event is passed to unblockComponentEvent(). "
        "Then the program asserts in debug builds, and does not assert in release builds.");

    // Given
    constexpr auto COMPLETION_REASON = ExecErrc::kFailed;
    auto event = ActivationSuccessful{IdentifierHash{process_name(0)}};

#ifndef NDEBUG
    // When, Then
    EXPECT_DEATH({ graph_->unblockComponentEvent(event, COMPLETION_REASON); }, "Assertion failed");
#else
    // When, Then
    graph_->unblockComponentEvent(event, COMPLETION_REASON);
#endif  // NDEBUG
}

class GraphActivationSourceTest : public GraphTest
{
  protected:
    void SetUp() override
    {
        GraphTest::SetUp();
        graph_->registerActiveRunTargetCallback([this](IdentifierHash target, RunTargetActivationSource source) {
            activations_.emplace_back(target, source);
        });
    }

    std::vector<std::pair<IdentifierHash, RunTargetActivationSource>> activations_{};
};

TEST_F(GraphActivationSourceTest, explicitRequestForFallbackIsStateManagerRequest)
{
    RecordProperty(
        "Description",
        "Test that a transition to the fallback Run Target that was not started as a recovery action is "
        "reported as kStateManagerRequest");

    graph_->startTransition(IdentifierHash{Graph::recovery_state_name});

    ASSERT_EQ(graph_->getState(), GraphState::kSuccess);
    ASSERT_EQ(activations_.size(), 1U);
    EXPECT_EQ(activations_[0].first, IdentifierHash{Graph::recovery_state_name});
    EXPECT_EQ(activations_[0].second, RunTargetActivationSource::kStateManagerRequest);
}

TEST_F(GraphActivationSourceTest, recoveryTransitionIsRecoveryAction)
{
    RecordProperty("Description", "Test that a transition started as a recovery action is reported as kRecoveryAction");

    graph_->startTransition(IdentifierHash{Graph::recovery_state_name}, RunTargetActivationSource::kRecoveryAction);

    ASSERT_EQ(graph_->getState(), GraphState::kSuccess);
    ASSERT_EQ(activations_.size(), 1U);
    EXPECT_EQ(activations_[0].second, RunTargetActivationSource::kRecoveryAction);
}

TEST_F(
    GraphActivationSourceTest,
    GivenActiveRunTarget_WhenSwitchToValidRunTarget_ThenTargetIsPendingAsRecoveryActionAndGraphCancels)
{
    RecordProperty(
        "Description",
        "Given an active Run Target. "
        "When switching to another valid Run Target with switchTo(). "
        "Then the run target is pending, with a recovery action source, "
        "and the graph cancels any ongoing transitions.");

    // Given
    graph_->startTransition(IdentifierHash{startup_.name});
    ASSERT_EQ(graph_->getState(), GraphState::kSuccess);

    // When
    const bool switched = graph_->switchTo(IdentifierHash{Graph::recovery_state_name});

    // Then
    EXPECT_TRUE(switched);
    const PendingTransition pending = graph_->getPendingTransition();
    EXPECT_EQ(pending.run_target, IdentifierHash{Graph::recovery_state_name});
    EXPECT_EQ(pending.source, RunTargetActivationSource::kRecoveryAction);
    EXPECT_EQ(graph_->getState(), GraphState::kUndefinedState);
}

TEST_F(GraphActivationSourceTest, GivenActiveRunTarget_WhenSwitchingToUnknownRunTarget_ThenNothingIsChanged)
{
    RecordProperty(
        "Description",
        "Given an active Run Target. "
        "When switching to an unknown Run Target with switchTo(). "
        "Then switchTo() fails and the graph state and pending target are unchanged.");

    // Given
    graph_->startTransition(IdentifierHash{startup_.name});
    ASSERT_EQ(graph_->getState(), GraphState::kSuccess);

    // When
    const bool switched = graph_->switchTo(IdentifierHash{"does_not_exist"});

    // Then
    EXPECT_FALSE(switched);
    EXPECT_EQ(graph_->getState(), GraphState::kSuccess);
    EXPECT_NE(graph_->getPendingTransition().run_target, IdentifierHash{"does_not_exist"});
}

TEST_F(GraphActivationSourceTest, recoverySourceDoesNotLeakIntoNextTransition)
{
    RecordProperty(
        "Description", "Test that a transition following a recovery action is reported as kStateManagerRequest again");

    graph_->startTransition(IdentifierHash{Graph::recovery_state_name}, RunTargetActivationSource::kRecoveryAction);
    graph_->startTransition(IdentifierHash{startup_.name});

    ASSERT_EQ(graph_->getState(), GraphState::kSuccess);
    ASSERT_EQ(activations_.size(), 2U);
    EXPECT_EQ(activations_[1].first, IdentifierHash{startup_.name});
    EXPECT_EQ(activations_[1].second, RunTargetActivationSource::kStateManagerRequest);
}

class GraphInitialTransitionTest : public GraphTest
{
};

TEST_F(GraphInitialTransitionTest, nothingToDo)
{
    RecordProperty("Description", "Test that the initial transition to an empty Run Target succeeds immediately");

    graph_->startInitialTransition(IdentifierHash{startup_.name});

    EXPECT_EQ(graph_->getState(), GraphState::kSuccess);
}

TEST_F(GraphInitialTransitionTest, jobFailure)
{
    RecordProperty("Description", "Test that startInitialTransition() sends the correct result due to a failing job");

    graph_->startInitialTransition(IdentifierHash{run_target_name(0)});

    const auto job = job_queue_->pop()->value();
    failActivationJob(job);
    graph_->handleComponentEvent(
        ActivationFailed{IdentifierHash{process_name(0)}, IComponent::RequestResult::kFailure});

    EXPECT_EQ(graph_->getState(), GraphState::kUndefinedState);
}

TEST_F(GraphInitialTransitionTest, cancel)
{
    RecordProperty(
        "Description", "Test that startInitialTransition() sends the correct result when the transition is cancelled");

    graph_->startInitialTransition(IdentifierHash{run_target_name(0)});

    graph_->cancel();

    // Job still in flight, so the graph remains in kAborting until it finishes.
    EXPECT_EQ(graph_->getState(), GraphState::kAborting);

    const auto job = job_queue_->pop()->value();
    executeJobSuccessfully(job);
    graph_->handleComponentEvent(ActivationSuccessful{IdentifierHash{process_name(0)}});

    EXPECT_EQ(graph_->getState(), GraphState::kUndefinedState);
}

class GraphOffTransitionTest : public GraphTest
{
};

TEST_F(GraphOffTransitionTest, normalShutdown)
{
    RecordProperty(
        "Description",
        "Test that startTransitionToOffState() correctly requests deactivation of a running component from internal "
        "graph state kSuccess");

    completeTransition(IdentifierHash{run_target_name(0)});

    const auto start_res = graph_->startTransitionToOffState();

    const auto job = job_queue_->pop();

    EXPECT_TRUE(start_res);
    EXPECT_TRUE(graph_->isTransitioningToOff());
    ASSERT_TRUE(job->has_value());
    EXPECT_EQ(job.value()->type, ComponentTaskType::kDeactivate);
    EXPECT_EQ(job->value().component.get().getIdentifier(), IdentifierHash{process_name(0)});
}

TEST_F(GraphOffTransitionTest, shutdownDuringTransition)
{
    RecordProperty(
        "Description",
        "Test that, in the case of a shutdown while a cancellation is in progress, no new transition is started");
    graph_->startTransition(IdentifierHash{run_target_name(0)});
    const auto first_pending_state = graph_->getPendingTransition().run_target;

    graph_->cancel();
    // Job still in flight, cancellation does not complete.
    EXPECT_EQ(graph_->getState(), GraphState::kAborting);

    const auto start_res = graph_->startTransitionToOffState();
    const auto second_pending_state = graph_->getPendingTransition().run_target;

    EXPECT_FALSE(start_res);
    EXPECT_EQ(first_pending_state, second_pending_state);
}

/// @brief Fixture whose configuration deliberately omits the "Off" Run Target, so the graph has to
/// create the node itself.
class GraphImplicitOffTargetTest : public GraphTest
{
  protected:
    void SetConfig() override
    {
        auto procs = generateProcessComponents(1);

        RunTargetConfig rt{};
        rt.name = run_target_name(0);
        rt.depends_on = {procs[0].name};

        std::vector<RunTargetConfig> rts{};
        rts.push_back(startup_);
        rts.push_back(std::move(rt));

        auto config = ConfigBuilder{}
                          .setComponents(std::move(procs))
                          .setRunTargets(std::move(rts))
                          .setInitialRunTarget("Startup")
                          .setFallbackRunTarget(std::move(fallback_))
                          .build();

        graph_config_ = config.takeGraph();
    }
};

TEST_F(GraphImplicitOffTargetTest, offRunTargetIsCreatedWhenNotConfigured)
{
    RecordProperty(
        "Description",
        "Test that the graph creates an Off Run Target when the configuration does not define one, so that a "
        "transition to Off still stops the running components");

    completeTransition(IdentifierHash{run_target_name(0)});

    // Without a generated Off node there would be nothing to transition to.
    ASSERT_TRUE(graph_->startTransitionToOffState());
    EXPECT_TRUE(graph_->isTransitioningToOff());

    const auto job = job_queue_->pop();
    ASSERT_TRUE(job->has_value());
    EXPECT_EQ(job->value().type, ComponentTaskType::kDeactivate);
    executeJobSuccessfully(job->value());
    graph_->handleComponentEvent(DeactivationComplete{job->value().component.get().getIdentifier()});

    EXPECT_EQ(graph_->getState(), GraphState::kSuccess);
    EXPECT_EQ(graph_->getRequestedRunTarget(), IdentifierHash{"Off"});
}

TEST_F(GraphImplicitOffTargetTest, offTransitionTimeoutFallsBackToDefault)
{
    RecordProperty(
        "Description",
        "Test that getOffStateTransitionTimeout returns the built-in default when the configuration does not define an "
        "Off Run Target");

    EXPECT_EQ(graph_->getOffStateTransitionTimeout(), internal::kDefaultOffStateTransitionTimeout);
}

TEST_F(GraphImplicitOffTargetTest, offRunTargetUsesDefaultTransitionTimeout)
{
    RecordProperty(
        "Description",
        "Test that the Off Run Target created by the graph uses the built-in default transition timeout");

    completeTransition(IdentifierHash{run_target_name(0)});

    const auto before = std::chrono::steady_clock::now();
    ASSERT_TRUE(graph_->startTransitionToOffState());
    const auto after = std::chrono::steady_clock::now();
    const std::chrono::milliseconds timeout = internal::kDefaultOffStateTransitionTimeout;

    EXPECT_FALSE(graph_->cancelTransitionIfTimedOut(before + timeout - 1ms));
    EXPECT_TRUE(graph_->cancelTransitionIfTimedOut(after + timeout));
}

/// @brief Fixture that configures the "Off" Run Target with a distinctive transition timeout.
class GraphOffStateTimeoutTest : public GraphTest
{
  protected:
    void SetConfig() override
    {
        auto procs = generateProcessComponents(1);
        auto rts = generateRunTargets(1);
        rts[1].depends_on = {procs[0].name};
        // The Off Run Target must be the last entry generateRunTargets() appends.
        ASSERT_EQ(rts.back().name, "Off");
        rts.back().transition_timeout_ms = kOffTimeoutMs;
        auto config = ConfigBuilder{}
                          .setComponents(std::move(procs))
                          .setRunTargets(std::move(rts))
                          .setInitialRunTarget("Startup")
                          .setFallbackRunTarget(std::move(fallback_))
                          .build();

        graph_config_ = config.takeGraph();
    }

    static constexpr std::uint32_t kOffTimeoutMs = 1234;
};

TEST_F(GraphOffStateTimeoutTest, returnsConfiguredOffTimeout)
{
    RecordProperty(
        "Description",
        "Test that getOffStateTransitionTimeout returns the transition_timeout_ms configured for the Off Run Target");

    EXPECT_EQ(graph_->getOffStateTransitionTimeout(), std::chrono::milliseconds{kOffTimeoutMs});
}

/// @brief Fixture with Run Targets that have different transition timeouts.
class GraphTransitionTimeoutTest : public GraphTest
{
  protected:
    void SetUp() override
    {
        GraphTest::SetUp();
        graph_->registerActiveRunTargetCallback([this](IdentifierHash target, RunTargetActivationSource source) {
            activations_.emplace_back(target, source);
        });
    }

    void SetConfig() override
    {
        // Off: short timeout, so that offTransitionRespectsTimeout can wait it out (the default is much longer).
        off_.transition_timeout_ms = kShortTimeoutMs;
        auto procs = generateProcessComponents(2);
        // test_process_1 is started only once test_process_0 is running.
        procs[1].component_properties.depends_on = {procs[0].name};
        auto rts = generateRunTargets(4);
        // RunTarget0: short timeout, starts test_process_0 and then test_process_1.
        rts[1].depends_on = {procs[1].name};
        rts[1].transition_timeout_ms = kShortTimeoutMs;
        // RunTarget1: long timeout.
        rts[2].depends_on = {procs[0].name};
        rts[2].transition_timeout_ms = kLongTimeoutMs;
        // RunTarget2: no timeout configured.
        rts[3].depends_on = {procs[0].name};
        // RunTarget3: short timeout.
        rts[4].depends_on = {procs[0].name};
        rts[4].transition_timeout_ms = kShortTimeoutMs;
        fallback_.transition_timeout_ms = kFallbackTimeoutMs;
        auto config = ConfigBuilder{}
                          .setComponents(std::move(procs))
                          .setRunTargets(std::move(rts))
                          .setInitialRunTarget("Startup")
                          .setFallbackRunTarget(std::move(fallback_))
                          .build();

        graph_config_ = config.takeGraph();
    }

    /// @brief Wait until a transition to a Run Target with the short timeout has expired.
    static void waitPastShortTimeout()
    {
        std::this_thread::sleep_for(std::chrono::milliseconds{2U * kShortTimeoutMs});
    }

    static constexpr std::uint32_t kShortTimeoutMs = 50;
    static constexpr std::uint32_t kLongTimeoutMs = 10000;
    static constexpr std::uint32_t kFallbackTimeoutMs = 4321;

    std::vector<std::pair<IdentifierHash, RunTargetActivationSource>> activations_{};
};

TEST_F(GraphTransitionTimeoutTest, fallbackTimeoutIsUsed)
{
    RecordProperty(
        "Description",
        "The transition timeout configured for the fallback Run Target is used for its transition; "
        "expiry triggers onCriticalError(kFallbackRunTarget).");

    completeTransition(IdentifierHash{run_target_name(2)});

    // Stopping test_process_0 keeps the transition to the fallback Run Target in progress.
    const auto before = std::chrono::steady_clock::now();
    graph_->startTransition(IdentifierHash{Graph::recovery_state_name});
    const auto after = std::chrono::steady_clock::now();
    ASSERT_EQ(graph_->getState(), GraphState::kInTransition);
    const std::chrono::milliseconds timeout{kFallbackTimeoutMs};

    // Before the deadline: no timeout fires, graph stays in kInTransition.
    EXPECT_FALSE(graph_->cancelTransitionIfTimedOut(before + timeout - 1ms));

    // After the deadline: timeout fires and onCriticalError(kFallbackRunTarget) is called.
    EXPECT_DEATH(
        {
            watchdog::MockCriticalError critical_error;
            EXPECT_CALL(critical_error, onCriticalError(watchdog::CriticalErrorType::kFallbackRunTarget, _));
            graph_->cancelTransitionIfTimedOut(after + timeout);
        },
        "onCriticalError\\(FallbackRunTarget\\)");
}

TEST_F(GraphTransitionTimeoutTest, zeroTimeoutDoesNotLimitActivation)
{
    RecordProperty("Description", "Test that an activation without a configured transition timeout never expires");

    graph_->startTransition(IdentifierHash{run_target_name(2)});
    const auto job = job_queue_->pop()->value();
    waitPastShortTimeout();

    EXPECT_FALSE(graph_->cancelTransitionIfTimedOut(std::chrono::steady_clock::now()));
    EXPECT_EQ(graph_->getState(), GraphState::kInTransition);

    executeJobSuccessfully(job);
    graph_->handleComponentEvent(ActivationSuccessful{IdentifierHash{process_name(0)}});
    EXPECT_EQ(graph_->getState(), GraphState::kSuccess);
}

TEST_F(GraphTransitionTimeoutTest, deadlineBoundary)
{
    RecordProperty(
        "Description", "Test that the transition timeout is reached exactly when the configured time has elapsed");

    const auto before = std::chrono::steady_clock::now();
    graph_->startTransition(IdentifierHash{run_target_name(1)});
    const auto after = std::chrono::steady_clock::now();
    const std::chrono::milliseconds timeout{kLongTimeoutMs};

    EXPECT_FALSE(graph_->cancelTransitionIfTimedOut(before + timeout - 1ms));
    EXPECT_EQ(graph_->getState(), GraphState::kInTransition);
    EXPECT_TRUE(graph_->cancelTransitionIfTimedOut(after + timeout));
    EXPECT_EQ(graph_->getState(), GraphState::kAborting);
}

TEST_F(GraphTransitionTimeoutTest, finishedTransitionIsNotCancelled)
{
    RecordProperty("Description", "Test that a transition which has already finished is not cancelled later");

    completeTransition(IdentifierHash{run_target_name(3)});
    waitPastShortTimeout();

    EXPECT_FALSE(graph_->cancelTransitionIfTimedOut(std::chrono::steady_clock::now()));
    EXPECT_EQ(graph_->getState(), GraphState::kSuccess);
}

TEST_F(GraphTransitionTimeoutTest, activationWithinTimeoutSucceeds)
{
    RecordProperty("Description", "Test that an activation finishing within its transition timeout succeeds");

    completeTransition(IdentifierHash{run_target_name(1)});

    ASSERT_EQ(activations_.size(), 1U);
    EXPECT_EQ(activations_[0].first, IdentifierHash{run_target_name(1)});
}

TEST_F(GraphTransitionTimeoutTest, expiredActivationIsCancelledWhileJobInFlight)
{
    RecordProperty(
        "Description",
        "Test that an expired activation which is cancelled while a job is in flight fails once the job finishes, "
        "as done by the ProcessGroupManager main loop");

    graph_->startTransition(IdentifierHash{run_target_name(3)});
    const auto job = job_queue_->pop()->value();
    waitPastShortTimeout();

    ASSERT_TRUE(graph_->cancelTransitionIfTimedOut(std::chrono::steady_clock::now()));
    EXPECT_EQ(graph_->getState(), GraphState::kAborting);

    executeJobSuccessfully(job);
    graph_->handleComponentEvent(ActivationSuccessful{IdentifierHash{process_name(0)}});

    EXPECT_EQ(graph_->getState(), GraphState::kUndefinedState);
    EXPECT_TRUE(activations_.empty());
}

TEST_F(GraphTransitionTimeoutTest, lateCompletionFailsTransition)
{
    RecordProperty(
        "Description",
        "Test that an activation completing after its transition timeout fails, even before the main loop checked "
        "the timeout");

    graph_->startTransition(IdentifierHash{run_target_name(3)});
    const auto job = job_queue_->pop()->value();
    waitPastShortTimeout();

    executeJobSuccessfully(job);
    graph_->handleComponentEvent(ActivationSuccessful{IdentifierHash{process_name(0)}});

    EXPECT_EQ(graph_->getState(), GraphState::kUndefinedState);
    EXPECT_TRUE(activations_.empty());
}

TEST_F(GraphTransitionTimeoutTest, lateInitialActivationReportsFallbackAsRecoveryAction)
{
    RecordProperty(
        "Description",
        "Test that the fallback Run Target activated after an expired initial activation is reported as "
        "kRecoveryAction");

    graph_->startInitialTransition(IdentifierHash{run_target_name(3)});
    const auto job = job_queue_->pop()->value();
    waitPastShortTimeout();
    executeJobSuccessfully(job);
    graph_->handleComponentEvent(ActivationSuccessful{IdentifierHash{process_name(0)}});
    ASSERT_EQ(graph_->getState(), GraphState::kUndefinedState);

    // As started by the ProcessGroupManager when the graph is in kUndefinedState.
    graph_->startTransition(IdentifierHash{Graph::recovery_state_name}, RunTargetActivationSource::kRecoveryAction);
    const auto deactivation = job_queue_->pop()->value();
    ASSERT_EQ(deactivation.type, ComponentTaskType::kDeactivate);
    executeJobSuccessfully(deactivation);
    graph_->handleComponentEvent(DeactivationComplete{IdentifierHash{process_name(0)}});

    ASSERT_EQ(graph_->getState(), GraphState::kSuccess);
    ASSERT_EQ(activations_.size(), 1U);
    EXPECT_EQ(activations_[0].first, IdentifierHash{Graph::recovery_state_name});
    EXPECT_EQ(activations_[0].second, RunTargetActivationSource::kRecoveryAction);
}

TEST_F(GraphTransitionTimeoutTest, noSuccessorIsStartedAfterDeadline)
{
    RecordProperty(
        "Description",
        "Test that no further component is started once the transition timeout has expired, even before the main "
        "loop checked the timeout");

    graph_->startTransition(IdentifierHash{run_target_name(0)});
    const auto job = job_queue_->pop()->value();
    ASSERT_EQ(job.component.get().getIdentifier(), IdentifierHash{process_name(0)});
    waitPastShortTimeout();

    executeJobSuccessfully(job);
    graph_->handleComponentEvent(ActivationSuccessful{IdentifierHash{process_name(0)}});

    EXPECT_FALSE(job_queue_->pop(1ms).has_value());
    EXPECT_EQ(graph_->getState(), GraphState::kUndefinedState);
}

TEST_F(GraphTransitionTimeoutTest, offTransitionRespectsTimeout)
{
    RecordProperty(
        "Description", "Test that a transition to Off is limited by its transition timeout like any other Run Target");

    completeTransition(IdentifierHash{run_target_name(1)});
    ASSERT_TRUE(graph_->startTransitionToOffState());
    ASSERT_EQ(graph_->getState(), GraphState::kInTransition);
    waitPastShortTimeout();

    EXPECT_TRUE(graph_->cancelTransitionIfTimedOut(std::chrono::steady_clock::now()));
    EXPECT_EQ(graph_->getState(), GraphState::kAborting);
}

TEST_F(GraphTransitionTimeoutTest, cancellationIsNotChargedToNextActivation)
{
    RecordProperty(
        "Description",
        "Test that the time taken to cancel a transition does not count towards the timeout of the next one");

    graph_->startTransition(IdentifierHash{run_target_name(1)});
    const auto old_job = job_queue_->pop()->value();
    graph_->cancel();
    ASSERT_EQ(graph_->getState(), GraphState::kAborting);

    // The cancelled activation takes longer to finish than the next Run Target's transition timeout.
    waitPastShortTimeout();
    executeJobSuccessfully(old_job);
    graph_->handleComponentEvent(ActivationSuccessful{IdentifierHash{process_name(0)}});
    ASSERT_EQ(graph_->getState(), GraphState::kUndefinedState);

    graph_->startTransition(IdentifierHash{run_target_name(3)});

    EXPECT_NE(graph_->getState(), GraphState::kUndefinedState);
    EXPECT_FALSE(graph_->cancelTransitionIfTimedOut(std::chrono::steady_clock::now()));
}

class GraphHandleComponentEventTest : public GraphTest
{
    void SetConfig() override
    {
        auto procs = generateProcessComponents(2);
        auto rts = generateRunTargets(1);
        rts[1].depends_on = {procs[0].name, procs[1].name};
        auto config = ConfigBuilder{}
                          .setComponents(std::move(procs))
                          .setRunTargets(std::move(rts))
                          .setInitialRunTarget("Startup")
                          .setFallbackRunTarget(std::move(fallback_))
                          .build();

        graph_config_ = config.takeGraph();
    }
};

TEST_F(GraphHandleComponentEventTest, failedFirstDuringTransition)
{
    RecordProperty(
        "Description",
        "Test that when more than one job is queued, the first failure invalidates the transition and stops the next "
        "job");
    graph_->startTransition(IdentifierHash{run_target_name(0)});  // Two nodes queued

    // Fail the first job
    const auto first_job = job_queue_->pop();
    graph_->handleComponentEvent(
        ActivationFailed{first_job->value().component.get().getIdentifier(), IComponent::RequestResult::kFailure});

    const auto second_job = job_queue_->pop();

    EXPECT_TRUE(second_job->value().stop_token.stop_requested());
    EXPECT_EQ(graph_->getState(), GraphState::kAborting);
}

TEST_F(GraphHandleComponentEventTest, failureFollowedBySuccessFails)
{
    RecordProperty(
        "Description", "Test that when more than one job is queued, a failure is not overwritten by a later success");

    graph_->startTransition(IdentifierHash{run_target_name(0)});  // Two nodes queued

    // Fail the first job
    const auto first_job = job_queue_->pop();
    graph_->handleComponentEvent(
        ActivationFailed{first_job->value().component.get().getIdentifier(), IComponent::RequestResult::kFailure});

    const auto second_job = job_queue_->pop();
    executeJobSuccessfully(second_job->value());
    graph_->handleComponentEvent(ActivationSuccessful{second_job->value().component.get().getIdentifier()});

    EXPECT_EQ(graph_->getState(), GraphState::kUndefinedState);
}

TEST_F(GraphHandleComponentEventTest, cancelAfterFailureStaysAborting)
{
    RecordProperty(
        "Description",
        "Test that calling cancel() after a failure already moved the graph to kAborting keeps it in kAborting "
        "until the remaining in-flight job finishes");

    graph_->startTransition(IdentifierHash{run_target_name(0)});  // Two nodes queued

    // Fail the first job
    const auto first_job = job_queue_->pop();
    graph_->handleComponentEvent(
        ActivationFailed{first_job->value().component.get().getIdentifier(), IComponent::RequestResult::kFailure});

    EXPECT_EQ(graph_->getState(), GraphState::kAborting);

    // A new request supersedes the already-aborting transition; the graph should remain in kAborting
    // because the second job is still in flight.
    graph_->cancel();
    EXPECT_EQ(graph_->getState(), GraphState::kAborting);

    const auto second_job = job_queue_->pop();
    executeJobSuccessfully(second_job->value());
    graph_->handleComponentEvent(ActivationSuccessful{second_job->value().component.get().getIdentifier()});

    EXPECT_EQ(graph_->getState(), GraphState::kUndefinedState);
}

TEST_F(GraphHandleComponentEventTest, unexpectedTerminationDuringSuccess)
{
    RecordProperty(
        "Description",
        "Test that an unexpected termination after a successful transition causes the graph to enter an "
        "undefined state");

    completeTransition(IdentifierHash{run_target_name(0)});

    auto* const component = findActivatedComponent(IdentifierHash{process_name(0)});
    ASSERT_NE(component, nullptr);

    EXPECT_EQ(
        component->tryHandleTermination(ProcessHandle{kPid, nullptr}, 134), IComponent::TerminationResult::kFailure);

    graph_->handleComponentEvent(UnexpectedTermination{component->getIdentifier()});

    EXPECT_EQ(graph_->getState(), GraphState::kUndefinedState);
}

TEST_F(GraphHandleComponentEventTest, unexpectedTerminationDuringTransition)
{
    RecordProperty(
        "Description",
        "Test that when an activated component terminates during a transition, the transition is aborted and the "
        "correct pending event set");

    graph_->startTransition(IdentifierHash{run_target_name(0)});

    const auto first_job = job_queue_->pop();
    executeJobSuccessfully(first_job->value());
    const auto component_index = first_job.value()->component.get().getIdentifier();
    graph_->handleComponentEvent(ActivationSuccessful{component_index});

    auto* const component = &first_job.value()->component.get();

    EXPECT_EQ(
        component->tryHandleTermination(ProcessHandle{kPid, nullptr}, 134), IComponent::TerminationResult::kFailure);

    graph_->handleComponentEvent(UnexpectedTermination{component_index});

    const auto second_job = job_queue_->pop();
    executeJobSuccessfully(second_job->value());
    graph_->handleComponentEvent(ActivationSuccessful{second_job->value().component.get().getIdentifier()});
}

/// @brief Graph with two processes configured with a restart recovery action and one without.
class GraphComponentRecoveryTest : public GraphTest
{
  protected:
    void SetConfig() override
    {
        auto procs = generateProcessComponents(3);
        procs[0].deployment_config.recovery_action = RestartAction{};
        procs[1].deployment_config.recovery_action = RestartAction{};
        auto rts = generateRunTargets(1);
        rts[1].depends_on = {procs[0].name, procs[1].name, procs[2].name};
        auto config = ConfigBuilder{}
                          .setComponents(std::move(procs))
                          .setRunTargets(std::move(rts))
                          .setInitialRunTarget("Startup")
                          .setFallbackRunTarget(std::move(fallback_))
                          .build();

        graph_config_ = config.takeGraph();
    }

    /// @brief PID of a process restarted by a recovery job.
    static constexpr osal::ProcessID kRestartedPid{101};

    /// @brief Simulates a crash of an active process as reported by the OS handler.
    /// @param process_index Index of the crashing process.
    /// @param pid PID of the crashing process: kPid after the initial activation, kRestartedPid after a recovery.
    void crash(int process_index, osal::ProcessID pid = kPid)
    {
        auto* const node = findActivatedComponent(IdentifierHash{process_name(process_index)});
        ASSERT_NE(node, nullptr);
        ASSERT_EQ(
            node->tryHandleTermination(ProcessHandle{pid, nullptr}, 134), IComponent::TerminationResult::kFailure);
        graph_->handleComponentEvent(UnexpectedTermination{node->getIdentifier()});
    }

    /// @brief Pops the next job and checks that it is a recovery of the given process.
    ComponentTask popRecoveryJob(int process_index)
    {
        const auto job = job_queue_->pop(1ms);
        EXPECT_TRUE(job.has_value());
        EXPECT_EQ(job->value().type, ComponentTaskType::kRecover);
        EXPECT_EQ(job->value().component.get().getIdentifier(), IdentifierHash{process_name(process_index)});
        return job->value();
    }

    /// @brief Executes a recovery job whose restart reaches the ready condition.
    /// @details The restart itself is the responsibility of the component, so it is simulated by activating the
    ///          component again. Only the reaction of the graph to the recovery result is under test here.
    void executeRecoveryJobSuccessfully(const ComponentTask& job)
    {
        EXPECT_CALL(process_interface_, startProcess)
            .WillOnce(DoAll(
                SetArgReferee<0>(kRestartedPid), SetArgReferee<1>(sync_), Return(osal::OsalReturnType::kSuccess)));
        EXPECT_CALL(*mock_process_map_, insertIfNotTerminated)
            .WillOnce(Return(SafeProcessMapInsertResult{SafeProcessMapReturnType::kInserted}));
        ASSERT_EQ(job.component.get().activate(job.stop_token), IComponent::RequestResult::kSuccess);
        graph_->handleComponentEvent(ComponentRecoverySuccessful{job.component.get().getIdentifier()});
    }

    void expectNoMoreJobs()
    {
        EXPECT_FALSE(job_queue_->pop(1ms).has_value());
    }

    const IdentifierHash active_run_target_{run_target_name(0)};
};

TEST_F(GraphComponentRecoveryTest, crashWithRestartActionRecoversToSuccess)
{
    RecordProperty(
        "Description",
        "Test that a crash of a component with a restart recovery action in kSuccess enters kComponentRecovery, "
        "queues a recover job and returns to kSuccess without reporting a new active Run Target");

    completeTransition(active_run_target_);
    int callback_calls = 0;
    graph_->registerActiveRunTargetCallback([&callback_calls](IdentifierHash, RunTargetActivationSource) {
        callback_calls++;
    });

    crash(0);

    EXPECT_EQ(graph_->getState(), GraphState::kComponentRecovery);
    const auto job = popRecoveryJob(0);
    EXPECT_FALSE(job.stop_token.stop_requested());
    expectNoMoreJobs();

    executeRecoveryJobSuccessfully(job);

    EXPECT_EQ(graph_->getState(), GraphState::kSuccess);
    EXPECT_EQ(graph_->getRequestedRunTarget(), active_run_target_);
    EXPECT_EQ(callback_calls, 0);
}

TEST_F(GraphComponentRecoveryTest, parallelRecoveriesReturnToSuccessAfterLast)
{
    RecordProperty(
        "Description",
        "Test that two components are recovered in parallel and the graph returns to kSuccess only after the last "
        "recovery succeeded");

    completeTransition(active_run_target_);

    crash(0);
    crash(1);
    const auto first_job = popRecoveryJob(0);
    const auto second_job = popRecoveryJob(1);

    graph_->handleComponentEvent(ComponentRecoverySuccessful{first_job.component.get().getIdentifier()});
    EXPECT_EQ(graph_->getState(), GraphState::kComponentRecovery);
    EXPECT_FALSE(second_job.stop_token.stop_requested());

    graph_->handleComponentEvent(ComponentRecoverySuccessful{second_job.component.get().getIdentifier()});
    EXPECT_EQ(graph_->getState(), GraphState::kSuccess);
}

TEST_F(GraphComponentRecoveryTest, recoveryFailedForLastJobGoesToUndefined)
{
    RecordProperty("Description", "Test that a failed recovery for the last job leads to kUndefinedState");

    completeTransition(active_run_target_);

    crash(0);
    const auto job = popRecoveryJob(0);
    graph_->handleComponentEvent(
        ComponentRecoveryFailed{job.component.get().getIdentifier(), IComponent::RequestResult::kTimeout});

    EXPECT_EQ(graph_->getState(), GraphState::kUndefinedState);
}

TEST_F(GraphComponentRecoveryTest, recoveryFailedStopsOtherRecoveries)
{
    RecordProperty(
        "Description",
        "Test that a failed recovery while another recovery is in flight moves the graph to kAborting, stops the "
        "other recovery and reaches kUndefinedState once it reports back");

    completeTransition(active_run_target_);

    crash(0);
    crash(1);
    const auto first_job = popRecoveryJob(0);
    const auto second_job = popRecoveryJob(1);

    graph_->handleComponentEvent(
        ComponentRecoveryFailed{first_job.component.get().getIdentifier(), IComponent::RequestResult::kFailure});

    EXPECT_EQ(graph_->getState(), GraphState::kAborting);
    EXPECT_TRUE(second_job.stop_token.stop_requested());

    graph_->handleComponentEvent(JobSkipped{second_job.component.get().getIdentifier()});
    EXPECT_EQ(graph_->getState(), GraphState::kUndefinedState);
}

TEST_F(GraphComponentRecoveryTest, crashWithoutRecoveryActionDuringRecoveryAborts)
{
    RecordProperty(
        "Description",
        "Test that a crash of a component without a recovery action during kComponentRecovery stops the ongoing "
        "recovery and moves the graph to kAborting, then to kUndefinedState");

    completeTransition(active_run_target_);

    crash(0);
    const auto job = popRecoveryJob(0);

    crash(2);

    EXPECT_EQ(graph_->getState(), GraphState::kAborting);
    EXPECT_TRUE(job.stop_token.stop_requested());
    expectNoMoreJobs();

    graph_->handleComponentEvent(JobSkipped{job.component.get().getIdentifier()});
    EXPECT_EQ(graph_->getState(), GraphState::kUndefinedState);
}

TEST_F(GraphComponentRecoveryTest, crashAgainAfterSuccessfulRecoveryRecoversAgain)
{
    RecordProperty(
        "Description",
        "Test that a component that crashes again after a successful recovery is recovered again, so there is no "
        "limit across recoveries");

    completeTransition(active_run_target_);

    crash(0);
    executeRecoveryJobSuccessfully(popRecoveryJob(0));
    ASSERT_EQ(graph_->getState(), GraphState::kSuccess);

    crash(0, kRestartedPid);

    EXPECT_EQ(graph_->getState(), GraphState::kComponentRecovery);
    const auto job = popRecoveryJob(0);
    EXPECT_FALSE(job.stop_token.stop_requested());
}

TEST_F(GraphComponentRecoveryTest, cancelDuringRecovery)
{
    RecordProperty(
        "Description",
        "Test that cancel() during kComponentRecovery stops the recovery, moves the graph to kAborting and to "
        "kUndefinedState once the recovery job reports back");

    completeTransition(active_run_target_);

    crash(0);
    const auto job = popRecoveryJob(0);

    graph_->cancel();

    EXPECT_EQ(graph_->getState(), GraphState::kAborting);
    EXPECT_TRUE(job.stop_token.stop_requested());

    graph_->handleComponentEvent(JobSkipped{job.component.get().getIdentifier()});
    EXPECT_EQ(graph_->getState(), GraphState::kUndefinedState);
}

TEST_F(GraphComponentRecoveryTest, crashWithRestartActionDuringTransitionAborts)
{
    RecordProperty(
        "Description",
        "Test that a crash of a component with a restart recovery action during a Run Target transition aborts the "
        "transition instead of starting a recovery");

    graph_->startTransition(active_run_target_);  // Three nodes queued
    std::vector<ComponentTask> other_jobs{};
    for (int i = 0; i < 3; i++)
    {
        const auto job = job_queue_->pop(1ms);
        ASSERT_TRUE(job.has_value());
        if (job->value().component.get().getIdentifier() == IdentifierHash{process_name(0)})
        {
            executeJobSuccessfully(job->value());
            activated_components_.push_back(&job->value().component.get());
            graph_->handleComponentEvent(ActivationSuccessful{job->value().component.get().getIdentifier()});
        }
        else
        {
            other_jobs.push_back(job->value());
        }
    }
    ASSERT_EQ(other_jobs.size(), 2U);
    ASSERT_EQ(graph_->getState(), GraphState::kInTransition);

    crash(0);

    EXPECT_EQ(graph_->getState(), GraphState::kAborting);
    expectNoMoreJobs();
    for (const auto& job : other_jobs)
    {
        EXPECT_TRUE(job.stop_token.stop_requested());
    }
}

TEST_F(GraphComponentRecoveryTest, crashWithoutRecoveryActionEscalates)
{
    RecordProperty(
        "Description",
        "Test that a crash of a component without a recovery action in kSuccess queues no recovery and escalates to "
        "kUndefinedState");

    completeTransition(active_run_target_);

    crash(2);

    EXPECT_EQ(graph_->getState(), GraphState::kUndefinedState);
    expectNoMoreJobs();
}

/// @brief Graph whose fallback_run_target keeps a recoverable component running, so that a component
///        can crash while the fallback Run Target is the active target.
class GraphUnrecoverableFailureTest : public GraphComponentRecoveryTest
{
  protected:
    void SetConfig() override
    {
        auto procs = generateProcessComponents(3);
        procs[0].deployment_config.recovery_action = RestartAction{};
        procs[1].deployment_config.recovery_action = RestartAction{};
        auto rts = generateRunTargets(1);
        rts[1].depends_on = {procs[0].name, procs[1].name, procs[2].name};
        // The fallback depends on proc[0], so proc[0] stays running while fallback_run_target is
        // active and can therefore crash during the fallback.
        fallback_.depends_on = {procs[0].name};
        auto config = ConfigBuilder{}
                          .setComponents(std::move(procs))
                          .setRunTargets(std::move(rts))
                          .setInitialRunTarget("Startup")
                          .setFallbackRunTarget(std::move(fallback_))
                          .build();

        graph_config_ = config.takeGraph();
    }
};

/// @brief Death-test alias so gtest runs these before non-death tests.
class GraphUnrecoverableFailureDeathTest : public GraphUnrecoverableFailureTest
{
};

TEST_F(GraphUnrecoverableFailureDeathTest, activationFailedDuringFallbackTriggersCriticalError)
{
    RecordProperty(
        "Description",
        "A component that fails to activate during the fallback_run_target transition calls "
        "onCriticalError(kFallbackRunTarget) immediately, without waiting for the graph to drain to kUndefinedState.");

    EXPECT_DEATH(
        {
            graph_->startTransition(Graph::fallback_run_target_id, RunTargetActivationSource::kRecoveryAction);
            ASSERT_EQ(graph_->getState(), GraphState::kInTransition);

            const auto job = job_queue_->pop(1ms);
            ASSERT_TRUE(job.has_value());

            watchdog::MockCriticalError critical_error;
            EXPECT_CALL(critical_error, onCriticalError(watchdog::CriticalErrorType::kFallbackRunTarget, _));

            graph_->handleComponentEvent(
                ActivationFailed{job->value().component.get().getIdentifier(), IComponent::RequestResult::kFailure});
        },
        "onCriticalError\\(FallbackRunTarget\\)");
}

TEST_F(GraphUnrecoverableFailureDeathTest, componentCrashDuringFallbackTriggersCriticalError)
{
    RecordProperty(
        "Description",
        "A crash of a component with a recovery action while fallback_run_target is active does not start a "
        "component recovery, but calls onCriticalError(kFallbackRunTarget) immediately.");

    // Make fallback_run_target the active target; its dependency proc[0] is running.
    completeTransition(IdentifierHash{Graph::recovery_state_name});

    EXPECT_DEATH(
        {
            watchdog::MockCriticalError critical_error;
            EXPECT_CALL(critical_error, onCriticalError(watchdog::CriticalErrorType::kFallbackRunTarget, _));
            crash(0);
        },
        "onCriticalError\\(FallbackRunTarget\\)");
}

TEST_F(GraphUnrecoverableFailureTest, activationFailureAfterForcedFallbackCancellationDoesNotTriggerCriticalError)
{
    RecordProperty(
        "Description",
        "An activation failure received after forced fallback cancellation does not trigger a critical error.");
    ASSERT_TRUE(graph_->startTransition(Graph::fallback_run_target_id, RunTargetActivationSource::kRecoveryAction));
    const auto job = job_queue_->pop(1ms);
    ASSERT_TRUE(job.has_value());
    ASSERT_EQ(job->value().type, ComponentTaskType::kActivate);
    static_cast<void>(graph_->setPendingState(active_run_target_));
    graph_->setRequestStartTime();
    graph_->cancel();
    ASSERT_EQ(graph_->getState(), GraphState::kAborting);
    EXPECT_TRUE(job->value().stop_token.stop_requested());
    // No MockCriticalError: an unexpected critical error would abort the test.
    graph_->handleComponentEvent(
        ActivationFailed{job->value().component.get().getIdentifier(), IComponent::RequestResult::kFailure});
    EXPECT_EQ(graph_->getState(), GraphState::kUndefinedState);
    EXPECT_EQ(graph_->getPendingTransition().run_target, active_run_target_);
}
TEST_F(GraphUnrecoverableFailureTest, componentCrashAfterForcedFallbackCancellationDoesNotTriggerCriticalError)
{
    RecordProperty(
        "Description",
        "A component crash received after forced fallback cancellation does not trigger a critical error.");
    completeTransition(active_run_target_);
    ASSERT_TRUE(graph_->startTransition(Graph::fallback_run_target_id, RunTargetActivationSource::kRecoveryAction));
    static_cast<void>(graph_->setPendingState(active_run_target_));
    graph_->setRequestStartTime();
    graph_->cancel();
    ASSERT_EQ(graph_->getState(), GraphState::kAborting);
    // No MockCriticalError: an unexpected critical error would abort the test.
    crash(0);
    EXPECT_EQ(graph_->getState(), GraphState::kAborting);
    while (const auto job = job_queue_->pop(1ms))
    {
        graph_->handleComponentEvent(JobSkipped{job->value().component.get().getIdentifier()});
    }
    EXPECT_EQ(graph_->getState(), GraphState::kUndefinedState);
    EXPECT_EQ(graph_->getPendingTransition().run_target, active_run_target_);
}

TEST_F(GraphUnrecoverableFailureTest, componentCrashOutsideFallbackDoesNotTriggerCriticalError)
{
    RecordProperty(
        "Description",
        "A crash of a component with a recovery action while an ordinary Run Target is active starts a "
        "component recovery as usual and does not call onCriticalError().");

    completeTransition(active_run_target_);

    // No MockCriticalError instance: any unexpected onCriticalError() call would ADD_FAILURE() + abort,
    // making this test fail naturally.
    crash(0);

    EXPECT_EQ(graph_->getState(), GraphState::kComponentRecovery);
}

/// @brief Graph with a single supervised process
class GraphSupervisionFailureTest : public GraphTest
{
  protected:
    void SetUp() override
    {
        ON_CALL(mock_factory_, constructSupervision).WillByDefault(InvokeWithoutArgs([]() {
            auto handle = std::make_unique<NiceMock<MockAliveSupervisionHandle>>();
            ON_CALL(*handle, activateSupervision).WillByDefault(Return(true));
            ON_CALL(*handle, deactivateSupervision).WillByDefault(Return(true));
            return handle;
        }));
        GraphTest::SetUp();
    }

    void SetConfig() override
    {
        auto procs = generateProcessComponents(1);
        auto& profile = procs[0].component_properties.application_profile;
        profile.application_type = ApplicationType::ReportingAndSupervised;
        profile.alive_supervision = ComponentAliveSupervision{10U, 1U, 0U, 0U};
        auto rts = generateRunTargets(1);
        rts[1].depends_on = {procs[0].name};
        auto config = ConfigBuilder{}
                          .setComponents(std::move(procs))
                          .setRunTargets(std::move(rts))
                          .setInitialRunTarget("Startup")
                          .setFallbackRunTarget(std::move(fallback_))
                          .build();

        graph_config_ = config.takeGraph();
    }
};

TEST_F(GraphSupervisionFailureTest, supervisionFailureKillsActiveComponent)
{
    RecordProperty(
        "Description",
        "Test that a supervision failure event is forwarded to the component, which kills its process if the "
        "failure belongs to the current process run");

    EXPECT_CALL(process_interface_, waitForkRunning(_, _)).WillOnce(Return(osal::OsalReturnType::kSuccess));
    completeTransition(IdentifierHash{run_target_name(0)});
    const auto component_id = IdentifierHash{process_name(0)};
    ASSERT_NE(findActivatedComponent(component_id), nullptr);

    EXPECT_CALL(process_interface_, forceTermination).WillOnce(Return(osal::OsalReturnType::kSuccess));

    // A failure timestamped after the supervision was started
    graph_->handleComponentEvent(SupervisionFailure{component_id, std::chrono::nanoseconds::max() - 1ns});
}

class GraphTransitionFailuresTest : public GraphTest
{
};

TEST_F(GraphTransitionFailuresTest, UnusualOrderOfFailures)
{
    RecordProperty(
        "Description",
        "Test that even if an unexpected termination is recieved before a successful activation, the graph reacts "
        "correctly");

    graph_->startTransition(IdentifierHash{run_target_name(0)});

    const auto first_job = job_queue_->pop();
    const auto component_id = first_job.value()->component.get().getIdentifier();

    graph_->handleComponentEvent(UnexpectedTermination{component_id});
    graph_->handleComponentEvent(ActivationSuccessful{component_id});

    EXPECT_EQ(graph_->getState(), GraphState::kUndefinedState) << "Graph should be in a final state";
}

class GraphCancelTest : public GraphTest
{
};

TEST_F(GraphCancelTest, notInTransition)
{
    RecordProperty(
        "Description", "Test that calling cancel() while the graph isn't in transition activates the undefined state");

    graph_->cancel();

    EXPECT_EQ(graph_->getState(), GraphState::kUndefinedState);
}

TEST_F(GraphCancelTest, cancelsOngoingTransition)
{
    RecordProperty("Description", "Test that cancel() stops and fails an ongoing transition");

    graph_->startInitialTransition(IdentifierHash{run_target_name(0)});

    graph_->cancel();

    // Job still in flight, so the graph remains in kAborting until it finishes.
    EXPECT_EQ(graph_->getState(), GraphState::kAborting);

    const auto job = job_queue_->pop();

    graph_->handleComponentEvent(JobSkipped{IdentifierHash{process_name(0)}});

    EXPECT_TRUE(job->value().stop_token.stop_requested());
    EXPECT_EQ(graph_->getState(), GraphState::kUndefinedState);
}

class GraphUtilitiesTest : public GraphTest
{
};

TEST_F(GraphUtilitiesTest, isValidRunTarget)
{
    RecordProperty(
        "Description",
        "Test that isValidRunTarget() reports true for a Run Target name that exists in the graph's "
        "configuration and false for one that doesn't.");

    EXPECT_TRUE(graph_->isValidRunTarget(IdentifierHash{run_target_name(0)}));
    EXPECT_TRUE(graph_->isValidRunTarget(IdentifierHash{startup_.name}));
    EXPECT_TRUE(graph_->isValidRunTarget(IdentifierHash{off_.name}));
    EXPECT_FALSE(graph_->isValidRunTarget(IdentifierHash{"NotARealRunTarget"}));
}

TEST_F(GraphUtilitiesTest, startTransitionWithUnrecognizedTargetDoesNotCrashOrTransition)
{
    RecordProperty(
        "Description",
        "Regression test for #541: startTransition() with a Run Target name that doesn't exist in the "
        "graph's configuration must not crash the daemon (via an unrecognized node reaching "
        "TransitionBuilder::createTransition()'s always-on assert). It should simply not start a "
        "transition, leaving the graph in whatever state it was already in.");

    const auto state_before = graph_->getState();

    bool started = true;
    EXPECT_NO_FATAL_FAILURE(started = graph_->startTransition(IdentifierHash{"NotARealRunTarget"}));

    EXPECT_FALSE(started);
    EXPECT_EQ(graph_->getState(), state_before);
}

TEST_F(GraphUtilitiesTest, forceKillProcesses)
{
    RecordProperty(
        "Description",
        "Verify that forceKillProcesses invokes the correct OSAL call on all ProcessInfoNode components");

    EXPECT_CALL(process_interface_, forceTermination).Times(1);

    // Start up the processes
    completeTransition(IdentifierHash{run_target_name(0)});

    graph_->forceKillProcesses();
}

TEST_F(GraphUtilitiesTest, toString)
{
    RecordProperty("Description", "Test that toString() returns a reasonable value for all enum values");

    for (auto i = 0; i <= static_cast<uint_least8_t>(GraphState::kComponentRecovery); i++)
    {
        const auto name = graph_->toString(static_cast<GraphState>(i));
        EXPECT_GT(name.length(), 2);
    }

    const auto undefined_name = graph_->toString(static_cast<GraphState>(100));
    EXPECT_GT(undefined_name.length(), 2);
}

TEST_F(GraphUtilitiesTest, gettersSetters)
{
    RecordProperty("Description", "Test that basic getters return the value the setter sets");

    const IdentifierHash pending_state{"Pending"};
    const auto previous_pending_state = graph_->getPendingTransition().run_target;
    EXPECT_EQ(graph_->setPendingState(pending_state), previous_pending_state);
    EXPECT_EQ(graph_->getPendingTransition().run_target, pending_state);
    EXPECT_EQ(graph_->getPendingTransition().source, RunTargetActivationSource::kStateManagerRequest);

    graph_->setPendingState(pending_state, RunTargetActivationSource::kRecoveryAction);
    EXPECT_EQ(graph_->getPendingTransition().run_target, pending_state);
    EXPECT_EQ(graph_->getPendingTransition().source, RunTargetActivationSource::kRecoveryAction);
    graph_->setPendingState(IdentifierHash{""});
    EXPECT_EQ(graph_->getPendingTransition().source, RunTargetActivationSource::kStateManagerRequest);

    const auto before_time = std::chrono::steady_clock::now();
    graph_->setRequestStartTime();
    const auto after_time = std::chrono::steady_clock::now();
    const auto graph_time = graph_->getRequestStartTime();
    EXPECT_GE(graph_time, before_time);
    EXPECT_LE(graph_time, after_time);
}

/// @brief RunTarget0 (one process, short timeout) recovers by switching to RunTarget1, which recovers back to
/// RunTarget0.
class GraphRunTargetRecoveryTest : public GraphTest
{
  protected:
    void SetConfig() override
    {
        auto procs = generateProcessComponents(1);
        auto rts = generateRunTargets(2);
        rts[1].depends_on = {procs[0].name};
        rts[1].transition_timeout_ms = kShortTimeoutMs;
        rts[1].recovery_action = {run_target_name(1)};
        rts[2].recovery_action = {run_target_name(0)};
        auto config = ConfigBuilder{}
                          .setComponents(std::move(procs))
                          .setRunTargets(std::move(rts))
                          .setInitialRunTarget("Startup")
                          .setFallbackRunTarget(std::move(fallback_))
                          .build();

        graph_config_ = config.takeGraph();
    }

    void expectRecoveryPendingFor(const std::string& run_target)
    {
        // kAborting while jobs of the cancelled transition are still in flight.
        EXPECT_THAT(graph_->getState(), AnyOf(GraphState::kUndefinedState, GraphState::kAborting));
        EXPECT_EQ(graph_->getPendingTransition().run_target, IdentifierHash{run_target});
        EXPECT_EQ(graph_->getPendingTransition().source, RunTargetActivationSource::kRecoveryAction);
    }

    void expectFallbackEscalation()
    {
        EXPECT_EQ(graph_->getState(), GraphState::kUndefinedState);
        EXPECT_EQ(graph_->getPendingTransition().run_target, IdentifierHash{""});
    }

    static constexpr std::uint32_t kShortTimeoutMs = 50;
};

TEST_F(
    GraphRunTargetRecoveryTest,
    GivenActiveRunTarget_WhenComponentWithoutRecoveryActionCrashes_ThenRunTargetRecoverySwitchesRunTarget)
{
    RecordProperty(
        "Description",
        "Given an active Run Target with a component that has no recovery action. "
        "When the component terminates unexpectedly. "
        "Then the Run Target recovery action switches to the configured recovery Run Target.");

    // Given
    completeTransition(IdentifierHash{run_target_name(0)});

    // When
    graph_->handleComponentEvent(UnexpectedTermination{IdentifierHash{process_name(0)}});

    // Then
    expectRecoveryPendingFor(run_target_name(1));
}

TEST_F(
    GraphRunTargetRecoveryTest,
    GivenTransitionInProgress_WhenComponentCrashes_ThenRunTargetRecoverySwitchesRunTarget)
{
    RecordProperty(
        "Description",
        "Given a Run Target transition in progress. "
        "When a component terminates unexpectedly. "
        "Then the Run Target recovery action switches to the configured recovery Run Target.");

    // Given
    completeTransition(IdentifierHash{run_target_name(0)});
    // RunTarget1 needs no process, so test_process_0 is being deactivated when it crashes.
    graph_->startTransition(IdentifierHash{run_target_name(1)});
    ASSERT_EQ(graph_->getState(), GraphState::kInTransition);

    // When
    graph_->handleComponentEvent(UnexpectedTermination{IdentifierHash{process_name(0)}});

    // Then
    EXPECT_EQ(graph_->getState(), GraphState::kAborting);
    EXPECT_EQ(graph_->getPendingTransition().run_target, IdentifierHash{run_target_name(0)});
    EXPECT_EQ(graph_->getPendingTransition().source, RunTargetActivationSource::kRecoveryAction);
}

TEST_F(GraphRunTargetRecoveryTest, GivenActivationInProgress_WhenActivationFails_ThenRunTargetRecoverySwitchesRunTarget)
{
    RecordProperty(
        "Description",
        "Given a Run Target activation in progress. "
        "When a component activation fails. "
        "Then the Run Target recovery action switches to the configured recovery Run Target.");

    // Given
    graph_->startTransition(IdentifierHash{run_target_name(0)});
    const auto job = job_queue_->pop();

    // When
    failActivationJob(job->value());
    graph_->handleComponentEvent(
        ActivationFailed{IdentifierHash{process_name(0)}, IComponent::RequestResult::kFailure});

    // Then
    expectRecoveryPendingFor(run_target_name(1));
}

TEST_F(
    GraphRunTargetRecoveryTest,
    GivenActivationInProgress_WhenTransitionTimesOut_ThenRunTargetRecoverySwitchesRunTarget)
{
    RecordProperty(
        "Description",
        "Given a Run Target activation in progress. "
        "When the transition timeout elapses. "
        "Then the transition is cancelled and the Run Target recovery action switches to the recovery Run Target.");

    // Given
    graph_->startTransition(IdentifierHash{run_target_name(0)});

    // When
    const bool timed_out = graph_->cancelTransitionIfTimedOut(
        std::chrono::steady_clock::now() + std::chrono::milliseconds{2U * kShortTimeoutMs});

    // Then
    EXPECT_TRUE(timed_out);
    expectRecoveryPendingFor(run_target_name(1));
}

TEST_F(GraphRunTargetRecoveryTest, GivenRecoveryTransitionInProgress_WhenActivationFails_ThenEscalatesToFallback)
{
    RecordProperty(
        "Description",
        "Given a recovery transition in progress. "
        "When a component activation fails. "
        "Then no further Run Target recovery is run and the graph escalates to the fallback Run Target.");

    // Given
    graph_->startTransition(IdentifierHash{run_target_name(0)}, RunTargetActivationSource::kRecoveryAction);
    const auto job = job_queue_->pop();

    // When
    failActivationJob(job->value());
    graph_->handleComponentEvent(
        ActivationFailed{IdentifierHash{process_name(0)}, IComponent::RequestResult::kFailure});

    // Then
    expectFallbackEscalation();
}

TEST_F(GraphRunTargetRecoveryTest, GivenCancelledTransition_WhenLateActivationFailureIsReported_ThenNoRecoveryIsRun)
{
    RecordProperty(
        "Description",
        "Given a transition that was cancelled while an activation job was still in flight. "
        "When that job reports its failure after the cancellation. "
        "Then no Run Target recovery is run.");

    // Given
    graph_->startTransition(IdentifierHash{run_target_name(0)});
    const auto job = job_queue_->pop();
    graph_->cancel();
    ASSERT_EQ(graph_->getState(), GraphState::kAborting);

    // When
    failActivationJob(job->value());
    graph_->handleComponentEvent(
        ActivationFailed{IdentifierHash{process_name(0)}, IComponent::RequestResult::kFailure});

    // Then
    expectFallbackEscalation();
}

TEST_F(GraphRunTargetRecoveryTest, GivenRunTargetWithoutValidRecoveryTarget_WhenRecoveryIsRun_ThenEscalatesToFallback)
{
    RecordProperty(
        "Description",
        "Given an active Run Target without a valid recovery Run Target. "
        "When the Run Target recovery is run. "
        "Then it fails and the graph escalates to the fallback Run Target.");

    // Given
    // The Startup Run Target is configured with an empty recovery target.
    completeTransition(IdentifierHash{"Startup"});

    // When
    const IComponent::RequestResult result = graph_->runTargetRecovery();

    // Then
    EXPECT_EQ(result, IComponent::RequestResult::kFailure);
    expectFallbackEscalation();
}

TEST_F(GraphRunTargetRecoveryTest, GivenFallbackRunTargetRequested_WhenRecoveryIsRun_ThenEscalatesToFallback)
{
    RecordProperty(
        "Description",
        "Given the fallback Run Target is the requested Run Target. "
        "When the Run Target recovery is run. "
        "Then no recovery action is executed and the graph escalates to the fallback Run Target.");

    // Given
    completeTransition(IdentifierHash{Graph::recovery_state_name});
    ASSERT_EQ(graph_->getRequestedRunTarget(), Graph::fallback_run_target_id);

    // When
    const IComponent::RequestResult result = graph_->runTargetRecovery();

    // Then
    EXPECT_EQ(result, IComponent::RequestResult::kFailure);
    expectFallbackEscalation();
}

TEST_F(GraphRunTargetRecoveryTest, GivenAbortingGraph_WhenRecoveryIsRun_ThenNothingIsDone)
{
    RecordProperty(
        "Description",
        "Given a graph that is aborting. "
        "When the Run Target recovery is run. "
        "Then it fails and the graph stays aborting.");

    // Given
    graph_->startTransition(IdentifierHash{run_target_name(0)});
    graph_->cancel();

    // When
    const IComponent::RequestResult result = graph_->runTargetRecovery();

    // Then
    EXPECT_EQ(result, IComponent::RequestResult::kFailure);
    EXPECT_EQ(graph_->getState(), GraphState::kAborting);
}
}  // namespace score::mw::lifecycle::internal
