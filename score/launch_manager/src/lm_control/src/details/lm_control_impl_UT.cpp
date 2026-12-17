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
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <new>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include "score/mw/lifecycle/details/lm_control_impl.hpp"

namespace score::mw::lifecycle::internal
{
namespace
{

using ::testing::_;
using ::testing::AllOf;
using ::testing::DoAll;
using ::testing::Field;
using ::testing::Invoke;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::SaveArg;
using ::testing::Throw;

// Opaque stand-ins for the mw::com discovery handle types.
struct FakeHandle
{
};
struct FakeFindHandle
{
};

using FindHandler = std::function<void(score::mw::com::ServiceHandleContainer<FakeHandle>, FakeFindHandle)>;

/// @brief The single mock all framework calls are routed to. Owned by the test.
class MwComMock
{
  public:
    MOCK_METHOD(score::Result<FakeFindHandle>, StartFindService, (FindHandler handler));
    MOCK_METHOD(score::Result<void>, StopFindService, ());
    MOCK_METHOD(score::Result<void>, CreateProxy, ());

    MOCK_METHOD(score::Result<void>, Subscribe, (std::size_t max_sample_count));
    MOCK_METHOD(score::Result<void>, SetReceiveHandler, (std::function<void()> handler));
    MOCK_METHOD(void, Unsubscribe, ());
    MOCK_METHOD((score::Result<std::vector<ActivationResult>>), GetNewSamples, (std::size_t max_count));

    MOCK_METHOD(score::Result<ActivateRunTargetResponse>, ActivateRunTarget, (const ActivateRunTargetRequest& request));
    MOCK_METHOD(score::Result<GetActiveRunTargetResponse>, GetActiveRunTarget, ());
    MOCK_METHOD(score::Result<ShutdownResponse>, Shutdown, ());
    MOCK_METHOD(score::Result<ShutdownResponse>, FastShutdown, ());
};

/// @brief Delegating adapter for LmControlProxy::activation_result.
struct FakeActivationEvent
{
    MwComMock* mock;

    // Mirrors mw::com: a single GetNewSamples() call never hands out more than the
    // max_sample_count agreed in Subscribe(), no matter how large the backlog is.
    std::size_t subscribed_max_count{0U};

    score::Result<void> Subscribe(std::size_t max_sample_count)
    {
        auto result = mock->Subscribe(max_sample_count);
        if (result.has_value())
        {
            subscribed_max_count = max_sample_count;
        }
        return result;
    }

    score::Result<void> SetReceiveHandler(std::function<void()> handler)
    {
        return mock->SetReceiveHandler(std::move(handler));
    }

    void Unsubscribe()
    {
        mock->Unsubscribe();
    }

    template <typename Callback>
    score::Result<std::size_t> GetNewSamples(Callback&& callback, std::size_t max_count)
    {
        const std::size_t effective_max_count = std::min(max_count, subscribed_max_count);
        auto samples_result = mock->GetNewSamples(effective_max_count);
        if (!samples_result.has_value())
        {
            return score::MakeUnexpected(ExecErrc::kCommunicationError);
        }
        auto samples = std::move(samples_result).value();

        // Uphold the mw::com contract even if a test stubs a larger batch than requested.
        const std::size_t delivered = std::min(samples.size(), effective_max_count);
        for (std::size_t i = 0U; i < delivered; ++i)
        {
            callback(&samples[i]);
        }
        return delivered;
    }
};

/// @brief Delegating adapter for LmControlProxy.
struct FakeProxy
{
    MwComMock* mock;
    FakeActivationEvent activation_result;

    explicit FakeProxy(MwComMock* m) : mock{m}, activation_result{m}
    {
    }

    score::Result<std::shared_ptr<ActivateRunTargetResponse>> activate_run_target(const ActivateRunTargetRequest& req)
    {
        auto result = mock->ActivateRunTarget(req);
        if (!result.has_value())
        {
            return score::MakeUnexpected(ExecErrc::kCommunicationError);
        }
        return std::make_shared<ActivateRunTargetResponse>(std::move(result).value());
    }

    score::Result<std::shared_ptr<GetActiveRunTargetResponse>> get_active_run_target()
    {
        auto result = mock->GetActiveRunTarget();
        if (!result.has_value())
        {
            return score::MakeUnexpected(ExecErrc::kCommunicationError);
        }
        return std::make_shared<GetActiveRunTargetResponse>(std::move(result).value());
    }

    score::Result<std::shared_ptr<ShutdownResponse>> shutdown()
    {
        auto result = mock->Shutdown();
        if (!result.has_value())
        {
            return score::MakeUnexpected(ExecErrc::kCommunicationError);
        }
        return std::make_shared<ShutdownResponse>(std::move(result).value());
    }

    score::Result<std::shared_ptr<ShutdownResponse>> fast_shutdown()
    {
        auto result = mock->FastShutdown();
        if (!result.has_value())
        {
            return score::MakeUnexpected(ExecErrc::kCommunicationError);
        }
        return std::make_shared<ShutdownResponse>(std::move(result).value());
    }
};

/// @brief Compile-time seam to inject the fake proxy into BasicLmControlImpl and to mock mw::com API calls.
struct FakeProxyTraits
{
    using Proxy = FakeProxy;
    using HandleType = FakeHandle;
    using FindServiceHandle = FakeFindHandle;

    /// @brief Stand-ins for mw::com's pointer-like wrappers, see MwComProxyTraits.
    template <typename ResponseType>
    using MethodResultPtr = std::shared_ptr<ResponseType>;
    template <typename SampleType>
    using SamplePtr = SampleType*;

    static inline MwComMock* mock{nullptr};

    template <typename Handler>
    static score::Result<FindServiceHandle> StartFindService(Handler&& handler, score::mw::com::InstanceSpecifier)
    {
        return mock->StartFindService(FindHandler{std::forward<Handler>(handler)});
    }

    static score::Result<void> StopFindService(FindServiceHandle)
    {
        return mock->StopFindService();
    }

    static score::Result<Proxy> Create(HandleType)
    {
        auto result = mock->CreateProxy();
        if (!result.has_value())
        {
            return score::MakeUnexpected(ExecErrc::kCommunicationError);
        }
        return FakeProxy{mock};
    }
};

using LmControlImplType = BasicLmControlImpl<FakeProxyTraits>;

constexpr std::string_view kValidSpecifier = "StateManager/LaunchManager/Instance";

ActivateRunTargetResponse Accepted()
{
    return ActivateRunTargetResponse{RequestStatus::kAccepted, ExecErrc::kGeneralError};
}

GetActiveRunTargetResponse Available(RunTargetName name)
{
    return GetActiveRunTargetResponse{QueryStatus::kAvailable, name};
}

/// @brief Builds a batch of activation results, one per Run Target name.
std::vector<ActivationResult> MakeSamples(std::initializer_list<std::string_view> run_target_names)
{
    std::vector<ActivationResult> samples{};
    samples.reserve(run_target_names.size());
    for (const auto name : run_target_names)
    {
        samples.push_back(ActivationResult{RunTargetName{name}, RunTargetActivationSource::kStateManagerRequest});
    }
    return samples;
}

class LmControlUT : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "interface-test");
        RecordProperty("DerivationTechnique", "equivalence-classes");

        FakeProxyTraits::mock = &mock_;

        // Sensible defaults so the "connected and healthy" path needs no per-test
        // wiring; tests override only the calls they care about.
        ON_CALL(mock_, StartFindService(_))
            .WillByDefault(DoAll(SaveArg<0>(&find_handler_), Return(score::Result<FakeFindHandle>{FakeFindHandle{}})));
        ON_CALL(mock_, StopFindService()).WillByDefault(Return(score::Result<void>{}));
        ON_CALL(mock_, CreateProxy()).WillByDefault(Return(score::Result<void>{}));
        ON_CALL(mock_, Subscribe(_)).WillByDefault(Return(score::Result<void>{}));
        ON_CALL(mock_, SetReceiveHandler(_))
            .WillByDefault(DoAll(SaveArg<0>(&receive_handler_), Return(score::Result<void>{})));
        ON_CALL(mock_, GetNewSamples(_)).WillByDefault(Invoke([](std::size_t) {
            return score::Result<std::vector<ActivationResult>>{std::vector<ActivationResult>{}};
        }));
        ON_CALL(mock_, ActivateRunTarget(_)).WillByDefault(Invoke([](const ActivateRunTargetRequest&) {
            return score::Result<ActivateRunTargetResponse>{Accepted()};
        }));
        ON_CALL(mock_, GetActiveRunTarget()).WillByDefault(Invoke([] {
            return score::Result<GetActiveRunTargetResponse>{Available(RunTargetName{"Running"})};
        }));
        ON_CALL(mock_, Shutdown()).WillByDefault(Invoke([] {
            return score::Result<ShutdownResponse>{ShutdownResponse{RequestStatus::kAccepted, ExecErrc::kGeneralError}};
        }));
        ON_CALL(mock_, FastShutdown()).WillByDefault(Invoke([] {
            return score::Result<ShutdownResponse>{ShutdownResponse{RequestStatus::kAccepted, ExecErrc::kGeneralError}};
        }));
    }

    void TearDown() override
    {
        FakeProxyTraits::mock = nullptr;
    }

    /// @brief Simulate mw::com discovering one matching instance.
    void ConnectService()
    {
        ASSERT_TRUE(find_handler_) << "StartFindService was never called";
        find_handler_(score::mw::com::ServiceHandleContainer<FakeHandle>{FakeHandle{}}, FakeFindHandle{});
    }

    /// @brief Simulate mw::com notifying that the service went away.
    void DisconnectService()
    {
        ASSERT_TRUE(find_handler_) << "StartFindService was never called";
        find_handler_(score::mw::com::ServiceHandleContainer<FakeHandle>{}, FakeFindHandle{});
    }

    /// @brief Build a successfully-constructed (but not yet connected) SUT.
    std::unique_ptr<LmControlImplType> MakeLmControl()
    {
        auto sut = std::make_unique<LmControlImplType>();
        EXPECT_TRUE(sut->init(kValidSpecifier).has_value());
        return sut;
    }

    /// @brief Build an already-connected SUT using the fixture defaults.
    std::unique_ptr<LmControlImplType> MakeConnected()
    {
        auto sut = MakeLmControl();
        ConnectService();
        return sut;
    }

    NiceMock<MwComMock> mock_;
    FindHandler find_handler_{};
    std::function<void()> receive_handler_{};
};

// ---------------------------------------------------------------------------
// Construction / discovery lifecycle
// ---------------------------------------------------------------------------

TEST_F(LmControlUT, InvalidSpecifierIsRejectedByInit)
{
    RecordProperty(
        "Description", "init() with an empty instance specifier returns kInvalidArguments and never starts discovery.");

    EXPECT_CALL(mock_, StartFindService(_)).Times(0);

    LmControlImplType sut{};
    const auto result = sut.init("");
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kInvalidArguments);
}

TEST_F(LmControlUT, StartFindServiceFailureIsReportedByInit)
{
    RecordProperty(
        "Description",
        "When StartFindService fails, init() returns kCommunicationError and the instance can be destroyed "
        "without stopping a search it never started.");

    EXPECT_CALL(mock_, StartFindService(_)).WillOnce(Return(score::MakeUnexpected(ExecErrc::kCommunicationError)));
    EXPECT_CALL(mock_, StopFindService()).Times(0);
    EXPECT_CALL(mock_, Unsubscribe()).Times(0);

    LmControlImplType sut{};
    const auto result = sut.init(kValidSpecifier);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kCommunicationError);
}

TEST_F(LmControlUT, StdExceptionDuringSetupIsReportedAsGeneralError)
{
    RecordProperty(
        "Description",
        "When a std::exception (e.g. std::bad_alloc on allocation failure) is thrown during setup, init() catches "
        "it and returns kGeneralError instead of propagating.");

    EXPECT_CALL(mock_, StartFindService(_)).WillOnce(Throw(std::bad_alloc{}));

    LmControlImplType sut{};
    const auto result = sut.init(kValidSpecifier);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kGeneralError);
}

TEST_F(LmControlUT, NonStdExceptionDuringSetupIsReportedAsGeneralError)
{
    RecordProperty(
        "Description",
        "When something not derived from std::exception is thrown during setup, init() still catches it and "
        "returns kGeneralError.");

    EXPECT_CALL(mock_, StartFindService(_)).WillOnce(Invoke([](FindHandler) -> score::Result<FakeFindHandle> {
        throw 42;
    }));

    LmControlImplType sut{};
    const auto result = sut.init(kValidSpecifier);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kGeneralError);
}

TEST_F(LmControlUT, InitStartsBackgroundDiscovery)
{
    RecordProperty(
        "Description", "init() with a valid specifier starts asynchronous service discovery via StartFindService.");

    EXPECT_CALL(mock_, StartFindService(_));

    LmControlImplType sut{};
    EXPECT_TRUE(sut.init(kValidSpecifier).has_value());
    EXPECT_TRUE(find_handler_);
}

TEST_F(LmControlUT, MethodsFailWhileNotYetConnected)
{
    RecordProperty(
        "Description",
        "Before the service is discovered, activate_run_target, get_active_run_target, lm_shutdown and "
        "lm_fast_shutdown return kCommunicationError without issuing any proxy calls.");

    EXPECT_CALL(mock_, ActivateRunTarget(_)).Times(0);
    EXPECT_CALL(mock_, GetActiveRunTarget()).Times(0);
    EXPECT_CALL(mock_, Shutdown()).Times(0);
    EXPECT_CALL(mock_, FastShutdown()).Times(0);

    auto sut = MakeLmControl();

    auto activate = sut->activate_run_target("Running", ActivationType::Queued);
    ASSERT_FALSE(activate.has_value());
    EXPECT_EQ(activate.error(), ExecErrc::kCommunicationError);

    auto get = sut->get_active_run_target();
    ASSERT_FALSE(get.has_value());
    EXPECT_EQ(get.error(), ExecErrc::kCommunicationError);

    auto shutdown = sut->lm_shutdown();
    ASSERT_FALSE(shutdown.has_value());
    EXPECT_EQ(shutdown.error(), ExecErrc::kCommunicationError);

    auto fast_shutdown = sut->lm_fast_shutdown();
    ASSERT_FALSE(fast_shutdown.has_value());
    EXPECT_EQ(fast_shutdown.error(), ExecErrc::kCommunicationError);
}

TEST_F(LmControlUT, DiscoveryCreatesProxySubscribesAndSetsHandler)
{
    RecordProperty(
        "Description",
        "On discovering the service, the SUT creates the proxy, subscribes to activation results and sets the "
        "receive handler.");

    EXPECT_CALL(mock_, CreateProxy());
    EXPECT_CALL(mock_, Subscribe(4U));  // must match kActivationResultSampleCount
    EXPECT_CALL(mock_, SetReceiveHandler(_));

    auto sut = MakeConnected();
    EXPECT_TRUE(receive_handler_);
}

TEST_F(LmControlUT, WaitForConnectionTimesOut)
{
    RecordProperty(
        "Description",
        "wait_for_connection returns kCommunicationError on timeout and when stopped via the stop token, and "
        "succeeds once the service has been discovered.");

    auto impl = MakeLmControl();
    ILmControl* const sut = impl.get();

    auto timed_out = sut->wait_for_connection(std::chrono::milliseconds(1));
    ASSERT_FALSE(timed_out.has_value());
    EXPECT_EQ(timed_out.error(), ExecErrc::kCommunicationError);
}

TEST_F(LmControlUT, WaitForConnectionStops)
{
    auto impl = MakeLmControl();
    ILmControl* const sut = impl.get();

    score::cpp::stop_source stop_source;
    stop_source.request_stop();
    auto stopped = sut->wait_for_connection(std::chrono::hours(1), stop_source.get_token());
    ASSERT_FALSE(stopped.has_value());
    EXPECT_EQ(stopped.error(), ExecErrc::kCommunicationError);
}

TEST_F(LmControlUT, WaitForConnectionWorks)
{
    auto impl = MakeLmControl();
    ILmControl* const sut = impl.get();

    ConnectService();
    EXPECT_TRUE(sut->wait_for_connection(std::chrono::milliseconds(1)).has_value());
}

TEST_F(LmControlUT, EmptyHandlesAreIgnored)
{
    RecordProperty(
        "Description", "A discovery callback with an empty handle container is ignored and no proxy is created.");

    EXPECT_CALL(mock_, CreateProxy()).Times(0);

    auto sut = MakeLmControl();
    ASSERT_TRUE(find_handler_);
    find_handler_(score::mw::com::ServiceHandleContainer<FakeHandle>{}, FakeFindHandle{});

    EXPECT_FALSE(sut->get_active_run_target().has_value());
}

TEST_F(LmControlUT, SecondDiscoveryCallbackIsIgnored)
{
    RecordProperty(
        "Description", "A second discovery callback after the proxy is already set up does not create another proxy.");

    EXPECT_CALL(mock_, CreateProxy()).Times(1);

    auto sut = MakeConnected();
    // A second notification after setup must not create another proxy.
    find_handler_(score::mw::com::ServiceHandleContainer<FakeHandle>{FakeHandle{}}, FakeFindHandle{});
}

TEST_F(LmControlUT, SynchronousDiscoveryDuringConstructionStopsFindingOnce)
{
    RecordProperty(
        "Description",
        "When discovery completes synchronously while init() is still running, the service discovery is still "
        "stopped exactly once, in the destructor.");

    EXPECT_CALL(mock_, StartFindService(_)).WillOnce(Invoke([](FindHandler handler) {
        handler(score::mw::com::ServiceHandleContainer<FakeHandle>{FakeHandle{}}, FakeFindHandle{});
        return score::Result<FakeFindHandle>{FakeFindHandle{}};
    }));
    // The destructor is the only place that stops discovery. The synchronous handler leaves the
    // search untouched, so init() can store the handle unconditionally.
    EXPECT_CALL(mock_, StopFindService()).Times(1);

    auto sut = MakeLmControl();
    EXPECT_TRUE(sut->get_active_run_target().has_value());
}

TEST_F(LmControlUT, DiscoveryCallbackAfterDestructionIsANoOp)
{
    RecordProperty(
        "Description",
        "A discovery callback dispatched after the instance was destroyed does not reach onServiceFound: "
        "the destructor expires the scope the callback is bound to.");

    {
        auto sut = MakeLmControl();
        ASSERT_TRUE(find_handler_) << "StartFindService was never called";
    }

    EXPECT_CALL(mock_, CreateProxy()).Times(0);

    // mw::com may still dispatch here - StopFindService() does not wait for an in-flight callback.
    find_handler_(score::mw::com::ServiceHandleContainer<FakeHandle>{FakeHandle{}}, FakeFindHandle{});
}

TEST_F(LmControlUT, ServiceWentAwayDisconnectsInstanceAndUnsubscribes)
{
    RecordProperty(
        "Description",
        "When the Launch Manager service goes away (empty handles container), the instance un-subscribes "
        "and subsequent method calls return kCommunicationError.");

    auto sut = MakeConnected();
    ASSERT_TRUE(sut->get_active_run_target().has_value());

    EXPECT_CALL(mock_, Unsubscribe()).Times(1);

    DisconnectService();

    auto get = sut->get_active_run_target();
    ASSERT_FALSE(get.has_value());
    EXPECT_EQ(get.error(), ExecErrc::kCommunicationError);
}

TEST_F(LmControlUT, ServiceWentAwayAllowsReconnectionWhenServiceReturns)
{
    RecordProperty(
        "Description",
        "When the Launch Manager service terminates and then reappears, the client reconnects cleanly, "
        "re-creates proxy, re-subscribes, and methods succeed again.");

    auto sut = MakeConnected();
    ASSERT_TRUE(sut->get_active_run_target().has_value());

    // Expect Unsubscribe once on disconnect, and once on final destruction of the reconnected proxy
    EXPECT_CALL(mock_, Unsubscribe()).Times(2);
    DisconnectService();

    auto get_disconnected = sut->get_active_run_target();
    ASSERT_FALSE(get_disconnected.has_value());
    EXPECT_EQ(get_disconnected.error(), ExecErrc::kCommunicationError);

    // Service comes back up: expects new proxy creation and subscription
    EXPECT_CALL(mock_, CreateProxy()).Times(1);
    EXPECT_CALL(mock_, Subscribe(_)).Times(1);
    EXPECT_CALL(mock_, SetReceiveHandler(_)).Times(1);

    ConnectService();
    EXPECT_TRUE(sut->get_active_run_target().has_value());
}

TEST_F(LmControlUT, SubscribeFailureLeavesInstanceDisconnected)
{
    RecordProperty(
        "Description",
        "When Subscribe fails during discovery, the instance stays disconnected and method calls return "
        "kCommunicationError.");

    EXPECT_CALL(mock_, Subscribe(_)).WillOnce(Return(score::MakeUnexpected(ExecErrc::kCommunicationError)));

    auto sut = MakeConnected();

    auto get = sut->get_active_run_target();
    ASSERT_FALSE(get.has_value());
    EXPECT_EQ(get.error(), ExecErrc::kCommunicationError);
}

TEST_F(LmControlUT, SetReceiveHandlerFailureLeavesInstanceDisconnected)
{
    RecordProperty(
        "Description",
        "When installing the receive handler fails during discovery, the instance stays disconnected and method "
        "calls return kCommunicationError.");

    EXPECT_CALL(mock_, SetReceiveHandler(_)).WillOnce(Return(score::MakeUnexpected(ExecErrc::kCommunicationError)));

    auto sut = MakeConnected();

    auto get = sut->get_active_run_target();
    ASSERT_FALSE(get.has_value());
    EXPECT_EQ(get.error(), ExecErrc::kCommunicationError);
}

TEST_F(LmControlUT, ProxyCreateFailureLeavesInstanceDisconnected)
{
    RecordProperty(
        "Description",
        "When proxy creation fails during discovery, no subscription is attempted and the instance stays "
        "disconnected.");

    EXPECT_CALL(mock_, CreateProxy()).WillOnce(Return(score::MakeUnexpected(ExecErrc::kCommunicationError)));
    EXPECT_CALL(mock_, Subscribe(_)).Times(0);

    auto sut = MakeConnected();

    EXPECT_FALSE(sut->get_active_run_target().has_value());
}

TEST_F(LmControlUT, StopFindServiceFailureOnDestructionIsTolerated)
{
    RecordProperty(
        "Description",
        "A StopFindService failure while tearing down is only logged; destruction still completes cleanly.");

    EXPECT_CALL(mock_, StopFindService()).WillOnce(Return(score::MakeUnexpected(ExecErrc::kInvalidArguments)));

    {
        auto sut = MakeConnected();
        EXPECT_TRUE(sut->get_active_run_target().has_value());
    }  // The failure inside the destructor is only logged.
}

// ---------------------------------------------------------------------------
// activate_run_target
// ---------------------------------------------------------------------------

TEST_F(LmControlUT, ActivateForwardsNameAndQueuedModeByDefault)
{
    RecordProperty(
        "Description", "activate_run_target forwards the Run Target name and defaults to queued activation mode.");

    auto sut = MakeConnected();

    EXPECT_CALL(
        mock_,
        ActivateRunTarget(AllOf(
            Field(&ActivateRunTargetRequest::run_target_name, RunTargetName{"Driving"}),
            Field(&ActivateRunTargetRequest::activation_type, ActivationType::Queued))))
        .WillOnce(Return(Accepted()));

    // Through the interface: that is where the ActivationType::Queued default lives.
    ILmControl& lm_control = *sut;
    EXPECT_TRUE(lm_control.activate_run_target("Driving").has_value());
}

TEST_F(LmControlUT, ActivateForcedMapsToForcedMode)
{
    RecordProperty("Description", "activate_run_target with ActivationType::Forced maps to forced activation mode.");

    auto sut = MakeConnected();

    EXPECT_CALL(mock_, ActivateRunTarget(Field(&ActivateRunTargetRequest::activation_type, ActivationType::Forced)))
        .WillOnce(Return(Accepted()));

    EXPECT_TRUE(sut->activate_run_target("Driving", ActivationType::Forced).has_value());
}

TEST_F(LmControlUT, ActivateRejectionSurfacesRejectionReason)
{
    RecordProperty("Description", "A rejected activation surfaces the rejection reason as the returned error.");

    auto sut = MakeConnected();

    EXPECT_CALL(mock_, ActivateRunTarget(_))
        .WillOnce(Return(ActivateRunTargetResponse{RequestStatus::kRejected, ExecErrc::kRequestQueueIsFull}));

    auto result = sut->activate_run_target("Driving", ActivationType::Queued);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kRequestQueueIsFull);
}

TEST_F(LmControlUT, ActivateTransportFailureReturnsCommunicationError)
{
    RecordProperty("Description", "A transport failure during activate_run_target is reported as kCommunicationError.");

    auto sut = MakeConnected();

    EXPECT_CALL(mock_, ActivateRunTarget(_)).WillOnce(Return(score::MakeUnexpected(ExecErrc::kFailed)));

    auto result = sut->activate_run_target("Driving", ActivationType::Queued);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kCommunicationError);
}

// ---------------------------------------------------------------------------
// get_active_run_target
// ---------------------------------------------------------------------------

TEST_F(LmControlUT, GetActiveRunTargetReturnsName)
{
    RecordProperty("Description", "get_active_run_target returns the currently active Run Target name.");

    auto sut = MakeConnected();

    EXPECT_CALL(mock_, GetActiveRunTarget()).WillOnce(Return(Available(RunTargetName{"Running"})));

    auto result = sut->get_active_run_target();
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(result.value(), "Running");
}

TEST_F(LmControlUT, GetActiveRunTargetNotAvailableReturnsActivationInProgress)
{
    RecordProperty(
        "Description", "When no active Run Target is available, get_active_run_target reports kActivationInProgress.");

    auto sut = MakeConnected();

    EXPECT_CALL(mock_, GetActiveRunTarget())
        .WillOnce(Return(GetActiveRunTargetResponse{QueryStatus::kNotAvailable, RunTargetName{}}));

    auto result = sut->get_active_run_target();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kActivationInProgress);
}

TEST_F(LmControlUT, GetActiveRunTargetTransportFailureReturnsCommunicationError)
{
    RecordProperty(
        "Description", "A transport failure during get_active_run_target is reported as kCommunicationError.");

    auto sut = MakeConnected();

    EXPECT_CALL(mock_, GetActiveRunTarget()).WillOnce(Return(score::MakeUnexpected(ExecErrc::kFailed)));

    auto result = sut->get_active_run_target();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kCommunicationError);
}

// ---------------------------------------------------------------------------
// lm_shutdown
// ---------------------------------------------------------------------------

TEST_F(LmControlUT, LmShutdownAcceptedReturnsSuccess)
{
    RecordProperty("Description", "lm_shutdown succeeds when the Launch Manager accepts the request.");

    auto sut = MakeConnected();

    EXPECT_CALL(mock_, Shutdown())
        .WillOnce(Return(ShutdownResponse{RequestStatus::kAccepted, ExecErrc::kGeneralError}));

    EXPECT_TRUE(sut->lm_shutdown().has_value());
}

TEST_F(LmControlUT, LmShutdownRejectionSurfacesRejectionReason)
{
    RecordProperty("Description", "A rejected shutdown request surfaces the rejection reason as the returned error.");

    auto sut = MakeConnected();

    EXPECT_CALL(mock_, Shutdown()).WillOnce(Return(ShutdownResponse{RequestStatus::kRejected, ExecErrc::kFailed}));

    auto result = sut->lm_shutdown();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kFailed);
}

TEST_F(LmControlUT, LmShutdownTransportFailureReturnsCommunicationError)
{
    RecordProperty("Description", "A transport failure during lm_shutdown is reported as kCommunicationError.");

    auto sut = MakeConnected();

    EXPECT_CALL(mock_, Shutdown()).WillOnce(Return(score::MakeUnexpected(ExecErrc::kFailed)));

    auto result = sut->lm_shutdown();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kCommunicationError);
}

TEST_F(LmControlUT, LmShutdownAfterServiceWentAwayReturnsCommunicationError)
{
    RecordProperty(
        "Description",
        "Once the Launch Manager service went away, e.g. because the Launch Manager has shut down, lm_shutdown "
        "returns kCommunicationError without issuing a proxy call.");

    auto sut = MakeConnected();
    ASSERT_TRUE(sut->lm_shutdown().has_value());

    DisconnectService();

    EXPECT_CALL(mock_, Shutdown()).Times(0);

    auto result = sut->lm_shutdown();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kCommunicationError);
}

// ---------------------------------------------------------------------------
// lm_fast_shutdown
// ---------------------------------------------------------------------------

TEST_F(LmControlUT, LmFastShutdownAcceptedReturnsSuccess)
{
    RecordProperty(
        "Description",
        "lm_fast_shutdown sends the fast shutdown request, not the regular one, and succeeds when the Launch Manager "
        "accepts it.");

    auto sut = MakeConnected();

    EXPECT_CALL(mock_, Shutdown()).Times(0);
    EXPECT_CALL(mock_, FastShutdown())
        .WillOnce(Return(ShutdownResponse{RequestStatus::kAccepted, ExecErrc::kGeneralError}));

    EXPECT_TRUE(sut->lm_fast_shutdown().has_value());
}

TEST_F(LmControlUT, LmFastShutdownRejectionSurfacesRejectionReason)
{
    RecordProperty(
        "Description",
        "A rejected fast shutdown request, e.g. because a shutdown was already requested, surfaces the rejection "
        "reason as the returned error.");

    auto sut = MakeConnected();

    EXPECT_CALL(mock_, FastShutdown())
        .WillOnce(Return(ShutdownResponse{RequestStatus::kRejected, ExecErrc::kShuttingDown}));

    auto result = sut->lm_fast_shutdown();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kShuttingDown);
}

TEST_F(LmControlUT, LmFastShutdownTransportFailureReturnsCommunicationError)
{
    RecordProperty("Description", "A transport failure during lm_fast_shutdown is reported as kCommunicationError.");

    auto sut = MakeConnected();

    EXPECT_CALL(mock_, FastShutdown()).WillOnce(Return(score::MakeUnexpected(ExecErrc::kFailed)));

    auto result = sut->lm_fast_shutdown();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kCommunicationError);
}

TEST_F(LmControlUT, LmFastShutdownAfterServiceWentAwayReturnsCommunicationError)
{
    RecordProperty(
        "Description",
        "Once the Launch Manager service went away, because the Launch Manager has exited after the fast "
        "shutdown, lm_fast_shutdown and lm_shutdown return kCommunicationError without issuing a proxy call.");

    auto sut = MakeConnected();
    ASSERT_TRUE(sut->lm_fast_shutdown().has_value());

    DisconnectService();

    EXPECT_CALL(mock_, FastShutdown()).Times(0);
    EXPECT_CALL(mock_, Shutdown()).Times(0);

    auto fast_shutdown = sut->lm_fast_shutdown();
    ASSERT_FALSE(fast_shutdown.has_value());
    EXPECT_EQ(fast_shutdown.error(), ExecErrc::kCommunicationError);

    auto shutdown = sut->lm_shutdown();
    ASSERT_FALSE(shutdown.has_value());
    EXPECT_EQ(shutdown.error(), ExecErrc::kCommunicationError);
}

// ---------------------------------------------------------------------------
// register_run_target_activation_callback + activation_result dispatch
// ---------------------------------------------------------------------------

TEST_F(LmControlUT, RegisterEmptyCallbackRejected)
{
    RecordProperty("Description", "Registering a null activation callback is rejected with kInvalidArguments.");

    auto sut = MakeLmControl();
    auto result = sut->register_run_target_activation_callback(nullptr);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error(), ExecErrc::kInvalidArguments);
}

TEST_F(LmControlUT, CallbackRegisteredBeforeConnectionIsUsedOnceConnected)
{
    RecordProperty(
        "Description",
        "Registering an activation callback before the service is discovered succeeds without reading samples, "
        "and the callback receives activation results once connected.");

    auto sut = MakeLmControl();

    std::optional<RunTargetName> name{};
    EXPECT_CALL(mock_, GetNewSamples(_)).Times(0);
    ASSERT_TRUE(sut->register_run_target_activation_callback([&](RunTargetActivationSource, RunTargetName n) {
                       name = n;
                   })
                    .has_value());
    ::testing::Mock::VerifyAndClearExpectations(&mock_);

    ConnectService();

    EXPECT_CALL(mock_, GetNewSamples(_)).WillOnce(Invoke([](std::size_t) {
        return score::Result<std::vector<ActivationResult>>{MakeSamples({"Running"})};
    }));

    ASSERT_TRUE(receive_handler_);
    receive_handler_();

    ASSERT_TRUE(name.has_value());
    EXPECT_EQ(name.value(), "Running");
}

TEST_F(LmControlUT, ActivationResultInvokesRegisteredCallback)
{
    RecordProperty(
        "Description",
        "A received activation_result sample is forwarded to the registered callback with its source and "
        "Run Target.");

    auto sut = MakeConnected();

    std::optional<RunTargetActivationSource> source{};
    std::optional<RunTargetName> name{};
    ASSERT_TRUE(sut->register_run_target_activation_callback([&](RunTargetActivationSource s, RunTargetName n) {
                       source = s;
                       name = n;
                   })
                    .has_value());

    EXPECT_CALL(mock_, GetNewSamples(_)).WillOnce(Invoke([](std::size_t) {
        std::vector<ActivationResult> samples;
        samples.push_back(ActivationResult{RunTargetName{"Recovery"}, RunTargetActivationSource::kRecoveryAction});
        return score::Result<std::vector<ActivationResult>>{std::move(samples)};
    }));

    ASSERT_TRUE(receive_handler_);
    receive_handler_();

    ASSERT_TRUE(name.has_value());
    EXPECT_EQ(name.value(), "Recovery");
    EXPECT_EQ(source.value(), RunTargetActivationSource::kRecoveryAction);
}

TEST_F(LmControlUT, InitialActivationSourceIsForwardedToCallback)
{
    RecordProperty(
        "Description",
        "An activation_result sample carrying kInitialActivation (the automatic first transition started by the "
        "Launch Manager on startup) is forwarded verbatim to the registered callback.");

    auto sut = MakeConnected();

    std::optional<RunTargetActivationSource> source{};
    std::optional<RunTargetName> name{};
    ASSERT_TRUE(sut->register_run_target_activation_callback([&](RunTargetActivationSource s, RunTargetName n) {
                       source = s;
                       name = n;
                   })
                    .has_value());

    EXPECT_CALL(mock_, GetNewSamples(_)).WillOnce(Invoke([](std::size_t) {
        std::vector<ActivationResult> samples;
        samples.push_back(ActivationResult{RunTargetName{"Initial"}, RunTargetActivationSource::kInitialActivation});
        return score::Result<std::vector<ActivationResult>>{std::move(samples)};
    }));

    ASSERT_TRUE(receive_handler_);
    receive_handler_();

    ASSERT_TRUE(name.has_value());
    EXPECT_EQ(name.value(), "Initial");
    EXPECT_EQ(source.value(), RunTargetActivationSource::kInitialActivation);
}

TEST_F(LmControlUT, ActivationResultBacklogExceedingSubscriptionIsDrainedInSeveralCalls)
{
    RecordProperty(
        "Description",
        "Number of available samples larger than subscribed max_sample_count is read with repeated GetNewSamples "
        "calls until a batch smaller than the maximum signals an empty queue; every sample is forwarded exactly once.");

    auto sut = MakeConnected();

    std::vector<RunTargetName> received{};
    ASSERT_TRUE(sut->register_run_target_activation_callback([&](RunTargetActivationSource, RunTargetName n) {
                       received.push_back(n);
                   })
                    .has_value());

    // Nine pending samples, but Subscribe(kActivationResultSampleCount == 4) caps every single
    // GetNewSamples call at four: two full batches, then a short one that ends the drain.
    EXPECT_CALL(mock_, GetNewSamples(4U))
        .WillOnce(Invoke([](std::size_t) {
            return score::Result<std::vector<ActivationResult>>{MakeSamples({"T0", "T1", "T2", "T3"})};
        }))
        .WillOnce(Invoke([](std::size_t) {
            return score::Result<std::vector<ActivationResult>>{MakeSamples({"T4", "T5", "T6", "T7"})};
        }))
        .WillOnce(Invoke([](std::size_t) {
            return score::Result<std::vector<ActivationResult>>{MakeSamples({"T8"})};
        }));

    ASSERT_TRUE(receive_handler_);
    receive_handler_();

    EXPECT_THAT(received, ::testing::ElementsAre("T0", "T1", "T2", "T3", "T4", "T5", "T6", "T7", "T8"));
}

TEST_F(LmControlUT, ActivationResultDrainStopsOnEmptyBatch)
{
    RecordProperty(
        "Description",
        "A receive handler firing with nothing retrievable issues exactly one GetNewSamples call and does not spin.");

    auto sut = MakeConnected();

    EXPECT_CALL(mock_, GetNewSamples(4U)).WillOnce(Invoke([](std::size_t) {
        return score::Result<std::vector<ActivationResult>>{std::vector<ActivationResult>{}};
    }));

    ASSERT_TRUE(receive_handler_);
    receive_handler_();
}

TEST_F(LmControlUT, ActivationResultWithoutCallbackIsDroppedSafely)
{
    RecordProperty(
        "Description", "An activation_result received with no registered callback is dropped without crashing.");

    auto sut = MakeConnected();

    EXPECT_CALL(mock_, GetNewSamples(_)).WillOnce(Invoke([](std::size_t) {
        std::vector<ActivationResult> samples;
        samples.push_back(ActivationResult{RunTargetName{"Running"}, RunTargetActivationSource::kStateManagerRequest});
        return score::Result<std::vector<ActivationResult>>{std::move(samples)};
    }));

    ASSERT_TRUE(receive_handler_);
    receive_handler_();  // no callback registered — must not crash
}

TEST_F(LmControlUT, ThrowingActivationCallbackIsContainedAndDrainContinues)
{
    RecordProperty(
        "Description",
        "An exception escaping the user activation callback is caught, the offending sample is dropped and "
        "the remaining samples of the batch are still forwarded.");

    auto sut = MakeConnected();

    std::vector<RunTargetName> received{};
    ASSERT_TRUE(sut->register_run_target_activation_callback([&](RunTargetActivationSource, RunTargetName n) {
                       received.push_back(n);
                       if (n == "Boom")
                       {
                           throw std::runtime_error{"callback failure"};
                       }
                   })
                    .has_value());

    EXPECT_CALL(mock_, GetNewSamples(_)).WillOnce(Invoke([](std::size_t) {
        return score::Result<std::vector<ActivationResult>>{MakeSamples({"T0", "Boom", "T1"})};
    }));

    ASSERT_TRUE(receive_handler_);
    receive_handler_();  // must neither terminate nor abort the drain

    EXPECT_THAT(received, ::testing::ElementsAre("T0", "Boom", "T1"));
}

TEST_F(LmControlUT, ActivationCallbackThrowingNonStdExceptionIsContained)
{
    RecordProperty(
        "Description", "An activation callback throwing something not derived from std::exception is caught as well.");

    auto sut = MakeConnected();

    ASSERT_TRUE(sut->register_run_target_activation_callback([](RunTargetActivationSource, RunTargetName) {
                       throw 42;
                   })
                    .has_value());

    EXPECT_CALL(mock_, GetNewSamples(_)).WillOnce(Invoke([](std::size_t) {
        return score::Result<std::vector<ActivationResult>>{MakeSamples({"Running"})};
    }));

    ASSERT_TRUE(receive_handler_);
    receive_handler_();  // must not terminate
}

TEST_F(LmControlUT, ActivationResultGetNewSamplesFailureIsTolerated)
{
    RecordProperty(
        "Description", "A GetNewSamples failure while reading activation results is tolerated without crashing.");

    auto sut = MakeConnected();

    EXPECT_CALL(mock_, GetNewSamples(_)).WillOnce(Return(score::MakeUnexpected(ExecErrc::kCommunicationError)));

    ASSERT_TRUE(receive_handler_);
    receive_handler_();  // error branch — must not crash
}

TEST_F(LmControlUT, LatestRegisteredCallbackWins)
{
    RecordProperty("Description", "The most recently registered activation callback replaces any earlier ones.");

    auto sut = MakeConnected();

    int first_calls{0};
    int second_calls{0};
    ASSERT_TRUE(sut->register_run_target_activation_callback([&](RunTargetActivationSource, RunTargetName) {
                       ++first_calls;
                   })
                    .has_value());
    ASSERT_TRUE(sut->register_run_target_activation_callback([&](RunTargetActivationSource, RunTargetName) {
                       ++second_calls;
                   })
                    .has_value());

    EXPECT_CALL(mock_, GetNewSamples(_)).WillOnce(Invoke([](std::size_t) {
        std::vector<ActivationResult> samples;
        samples.push_back(ActivationResult{RunTargetName{"Running"}, RunTargetActivationSource::kStateManagerRequest});
        return score::Result<std::vector<ActivationResult>>{std::move(samples)};
    }));

    ASSERT_TRUE(receive_handler_);
    receive_handler_();

    EXPECT_EQ(first_calls, 0);
    EXPECT_EQ(second_calls, 1);
}

class LmControlWaitForConnectionTest : public LmControlUT
{
};

TEST_F(LmControlWaitForConnectionTest, ConfirmsNotificationRegistrationBeforeCallbackDrains)
{
    RecordProperty(
        "Description",
        "Once connected run wait_for_connection."
        "Registering the callback afterwards reads the pending activation results."
        "Sample sent before the registration took effect (no notification) is therefore still delivered.");

    auto sut = MakeLmControl();
    ConnectService();

    EXPECT_CALL(mock_, GetActiveRunTarget())
        .WillOnce(Return(score::Result<GetActiveRunTargetResponse>{Available(RunTargetName{"Startup"})}));
    EXPECT_CALL(mock_, GetNewSamples(_)).Times(0);

    ILmControl& lm_control = *sut;
    ASSERT_TRUE(lm_control.wait_for_connection(std::chrono::milliseconds(1)).has_value());
    ::testing::Mock::VerifyAndClearExpectations(&mock_);

    // A sample the LM sent before it processed our registration: stored, but never notified.
    EXPECT_CALL(mock_, GetActiveRunTarget()).Times(0);
    EXPECT_CALL(mock_, GetNewSamples(_)).WillOnce(Invoke([](std::size_t) {
        std::vector<ActivationResult> samples;
        samples.push_back(ActivationResult{RunTargetName{"Startup"}, RunTargetActivationSource::kInitialActivation});
        return score::Result<std::vector<ActivationResult>>{std::move(samples)};
    }));

    std::optional<RunTargetActivationSource> source{};
    std::optional<RunTargetName> name{};
    ASSERT_TRUE(sut->register_run_target_activation_callback([&](RunTargetActivationSource s, RunTargetName n) {
                       source = s;
                       name = n;
                   })
                    .has_value());

    ASSERT_TRUE(name.has_value());
    EXPECT_EQ(name.value(), "Startup");
    EXPECT_EQ(source.value(), RunTargetActivationSource::kInitialActivation);
}

TEST_F(LmControlWaitForConnectionTest, NoWaitMeansNoGetActive)
{
    RecordProperty(
        "Description",
        "Registering the activation callback without waiting for the connection, only drain the pending samples.");

    auto sut = MakeConnected();

    EXPECT_CALL(mock_, GetActiveRunTarget()).Times(0);
    EXPECT_CALL(mock_, GetNewSamples(_)).Times(1);

    EXPECT_TRUE(sut->register_run_target_activation_callback([](RunTargetActivationSource, RunTargetName) {
                   })
                    .has_value());
}

TEST_F(LmControlWaitForConnectionTest, Failed)
{
    RecordProperty(
        "Description",
        "If the round trip that confirms the notification registration fails, wait_for_connection still succeeds "
        "and registering the callback still reads the pending activation results.");

    auto sut = MakeConnected();

    EXPECT_CALL(mock_, GetActiveRunTarget()).WillOnce(Return(score::MakeUnexpected(ExecErrc::kCommunicationError)));
    EXPECT_CALL(mock_, GetNewSamples(_)).Times(1);

    ILmControl& lm_control = *sut;
    EXPECT_TRUE(lm_control.wait_for_connection(std::chrono::milliseconds(1)).has_value());
    EXPECT_TRUE(sut->register_run_target_activation_callback([](RunTargetActivationSource, RunTargetName) {
                   })
                    .has_value());
}

// ---------------------------------------------------------------------------
// Destruction
// ---------------------------------------------------------------------------

TEST_F(LmControlUT, DestructorStopsDiscoveryWhenNeverConnected)
{
    RecordProperty("Description", "Destroying a never-connected instance stops discovery and does not unsubscribe.");

    EXPECT_CALL(mock_, StopFindService()).Times(1);
    EXPECT_CALL(mock_, Unsubscribe()).Times(0);

    {
        auto sut = MakeLmControl();
    }
}

TEST_F(LmControlUT, DestructorUnsubscribesWhenConnected)
{
    RecordProperty("Description", "Destroying a connected instance unsubscribes from the activation_result event.");

    EXPECT_CALL(mock_, Unsubscribe()).Times(1);

    MakeConnected().reset();
}

// ---------------------------------------------------------------------------
// RunTargetActivationSource stringification
// ---------------------------------------------------------------------------

TEST(RunTargetActivationSourceUT, StreamInsertionRendersEachSourceAsItsName)
{
    RecordProperty("Description", "operator<< renders every RunTargetActivationSource value as its enumerator name.");

    auto to_string = [](RunTargetActivationSource source) {
        std::ostringstream oss;
        oss << source;
        return oss.str();
    };

    EXPECT_EQ(to_string(RunTargetActivationSource::kInitialActivation), "kInitialActivation");
    EXPECT_EQ(to_string(RunTargetActivationSource::kStateManagerRequest), "kStateManagerRequest");
    EXPECT_EQ(to_string(RunTargetActivationSource::kRecoveryAction), "kRecoveryAction");
}

TEST(RunTargetActivationSourceUT, StreamInsertionRendersUnknownSourceAsNumericValue)
{
    RecordProperty(
        "Description", "operator<< falls back to the numeric value for an out-of-range RunTargetActivationSource.");

    std::ostringstream oss;
    oss << static_cast<RunTargetActivationSource>(99U);
    EXPECT_EQ(oss.str(), "99");
}

// ---------------------------------------------------------------------------
// ActivationType stringification
// ---------------------------------------------------------------------------

TEST(ActivationTypeUT, ToStringReturnsTheNameOfEachActivationType)
{
    RecordProperty("Description", "to_string returns the enumerator name of every ActivationType value.");

    EXPECT_EQ(to_string(ActivationType::Queued), "Queued");
    EXPECT_EQ(to_string(ActivationType::Forced), "Forced");
}

TEST(ActivationTypeUT, ToStringReturnsUnknownForAnOutOfRangeValue)
{
    RecordProperty("Description", "to_string returns \"Unknown\" for an out-of-range ActivationType value.");

    EXPECT_EQ(to_string(static_cast<ActivationType>(99U)), "Unknown");
}

}  // namespace
}  // namespace score::mw::lifecycle::internal
