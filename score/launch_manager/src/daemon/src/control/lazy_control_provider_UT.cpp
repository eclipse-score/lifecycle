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

#include "score/mw/launch_manager/control/lazy_control_provider.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace score::mw::lifecycle::internal
{
namespace
{

// Generous, only reached when the code under test deadlocks.
constexpr std::chrono::seconds kTimeout{30};

/// @brief Releases all participants at the same moment (std::latch is not available in C++17).
class StartGate
{
  public:
    explicit StartGate(int participants) : missing_{participants}
    {
    }

    void arrive_and_wait()
    {
        std::unique_lock<std::mutex> lock{mutex_};
        if (--missing_ == 0)
        {
            released_.notify_all();
            return;
        }
        released_.wait(lock, [this] {
            return missing_ == 0;
        });
    }

  private:
    std::mutex mutex_;
    std::condition_variable released_;
    int missing_;
};

/// @brief Stand-in for BasicControlProvider with a scriptable static Create().
class FakeProvider
{
  public:
    static Result<std::unique_ptr<FakeProvider>> Create(IRunTargetControl* control) noexcept
    {
        ++create_calls;
        last_control = control;

        std::function<void()> hook;
        {
            const std::lock_guard<std::mutex> lock{state_mutex};
            hook = create_hook;
        }
        if (hook)
        {
            hook();
        }

        if (failures_left > 0)
        {
            --failures_left;
            return MakeUnexpected(ExecErrc::kCommunicationError);
        }

        ++alive;
        return std::unique_ptr<FakeProvider>{new FakeProvider{}};
    }

    ~FakeProvider()
    {
        --alive;
    }

    void publishActivationResult(IdentifierHash run_target, RunTargetActivationSource) noexcept
    {
        last_published = run_target.data();
        ++published;
    }

    static void ResetStatics()
    {
        create_calls = 0;
        failures_left = 0;
        alive = 0;
        published = 0;
        last_published = 0;
        last_control = nullptr;
        const std::lock_guard<std::mutex> lock{state_mutex};
        create_hook = nullptr;
    }

    static void SetCreateHook(std::function<void()> hook)
    {
        const std::lock_guard<std::mutex> lock{state_mutex};
        create_hook = std::move(hook);
    }

    static inline std::atomic<int> create_calls{0};
    static inline std::atomic<int> failures_left{0};
    static inline std::atomic<int> alive{0};
    static inline std::atomic<int> published{0};
    static inline std::atomic<std::size_t> last_published{0};
    static inline std::atomic<IRunTargetControl*> last_control{nullptr};

  private:
    FakeProvider() = default;

    static inline std::mutex state_mutex;
    static inline std::function<void()> create_hook;
};

/// @brief Keeps the callback registered by attach() so tests can fire it like the main loop does.
class FakeRunTargetControl : public IRunTargetControl
{
  public:
    score::Result<IdentifierHash> getActiveRunTarget() const noexcept override
    {
        return MakeUnexpected(ExecErrc::kActivationInProgress);
    }

    score::Result<void> setRequestedRunTarget(IdentifierHash, bool) noexcept override
    {
        return {};
    }

    void registerActiveRunTargetCallback(ActivationCallbackT callback) noexcept override
    {
        ++registrations;
        callback_ = std::move(callback);
    }

    void fire(std::string_view run_target = "lazy_cp_ut_run_target")
    {
        callback_(IdentifierHash{run_target}, RunTargetActivationSource::kStateManagerRequest);
    }

    int registrations{0};

  private:
    ActivationCallbackT callback_;
};

using TestLazyProvider = LazyControlProvider<FakeProvider>;

class LazyControlProviderUT : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "interface-test");
        RecordProperty("DerivationTechnique", "equivalence-classes");
        FakeProvider::ResetStatics();
    }

    void TearDown() override
    {
        FakeProvider::ResetStatics();
    }

    FakeRunTargetControl control_;
};

TEST_F(LazyControlProviderUT, StaticAssertionsCompiled)
{
    RecordProperty("Description", "The activation callback captures `this`, so the object must never relocate.");

    static_assert(!std::is_move_constructible_v<TestLazyProvider>);
    static_assert(!std::is_move_assignable_v<TestLazyProvider>);
    static_assert(!std::is_copy_constructible_v<TestLazyProvider>);
    static_assert(!std::is_copy_assignable_v<TestLazyProvider>);
    SUCCEED();
}

TEST_F(LazyControlProviderUT, Attach_RegistersCallbackWithoutCreatingProvider)
{
    RecordProperty("Description", "attach() registers the callback but must not touch mw::com.");

    TestLazyProvider lazy;
    lazy.attach(control_);

    EXPECT_EQ(control_.registrations, 1);
    EXPECT_EQ(FakeProvider::create_calls, 0);
}

TEST_F(LazyControlProviderUT, EnsureOffered_CalledTwice_CreatesOnce)
{
    RecordProperty("Description", "The service is offered once; later calls return the first success.");

    TestLazyProvider lazy;
    lazy.attach(control_);

    EXPECT_TRUE(lazy.ensureOffered().has_value());
    EXPECT_TRUE(lazy.ensureOffered().has_value());

    EXPECT_EQ(FakeProvider::create_calls, 1);
    EXPECT_EQ(FakeProvider::alive, 1);
    EXPECT_EQ(FakeProvider::last_control, &control_);
}

TEST_F(LazyControlProviderUT, EnsureOffered_FailureThenSuccess_Retries)
{
    RecordProperty(
        "Description",
        "A failed creation is reported and keeps no provider, so the next State Manager start tries again.");

    FakeProvider::failures_left = 1;
    TestLazyProvider lazy;
    lazy.attach(control_);

    const auto first = lazy.ensureOffered();
    ASSERT_FALSE(first.has_value());
    EXPECT_EQ(static_cast<ExecErrc>(*first.error()), ExecErrc::kCommunicationError);
    EXPECT_EQ(FakeProvider::alive, 0);

    EXPECT_TRUE(lazy.ensureOffered().has_value());
    EXPECT_EQ(FakeProvider::create_calls, 2);
    EXPECT_EQ(FakeProvider::alive, 1);
}

TEST_F(LazyControlProviderUT, EnsureOffered_WithoutAttach_Aborts)
{
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Offering before attach() could never deliver activation results.");

    TestLazyProvider lazy;
    EXPECT_DEATH(static_cast<void>(lazy.ensureOffered()), "attach\\(\\) must be called before ensureOffered\\(\\)");
}

TEST_F(LazyControlProviderUT, ActivationBeforeOffering_LatestIsPublishedOnOffering)
{
    RecordProperty(
        "Description",
        "A State Manager that starts after the first activation still gets the current run target, so the "
        "latest activation before offering is published once the service is offered.");

    TestLazyProvider lazy;
    lazy.attach(control_);

    control_.fire("first");
    control_.fire("second");
    EXPECT_EQ(FakeProvider::published, 0);

    ASSERT_TRUE(lazy.ensureOffered().has_value());

    EXPECT_EQ(FakeProvider::published, 1);
    EXPECT_EQ(FakeProvider::last_published, IdentifierHash{"second"}.data());
}

TEST_F(LazyControlProviderUT, NoActivationBeforeOffering_NothingPublishedOnOffering)
{
    RecordProperty("Description", "Offering does not invent an activation result.");

    TestLazyProvider lazy;
    lazy.attach(control_);

    ASSERT_TRUE(lazy.ensureOffered().has_value());

    EXPECT_EQ(FakeProvider::published, 0);
}

TEST_F(LazyControlProviderUT, ActivationBeforeFailedOffering_IsPublishedOnRetry)
{
    RecordProperty("Description", "A failed creation does not lose the activation that is waiting to be published.");

    FakeProvider::failures_left = 1;
    TestLazyProvider lazy;
    lazy.attach(control_);
    control_.fire();

    ASSERT_FALSE(lazy.ensureOffered().has_value());
    ASSERT_TRUE(lazy.ensureOffered().has_value());

    EXPECT_EQ(FakeProvider::published, 1);
}

TEST_F(LazyControlProviderUT, ActivationAfterOffering_IsForwarded)
{
    RecordProperty("Description", "Once the provider exists, activation results reach it.");

    TestLazyProvider lazy;
    lazy.attach(control_);
    ASSERT_TRUE(lazy.ensureOffered().has_value());

    control_.fire();
    control_.fire();

    EXPECT_EQ(FakeProvider::published, 2);
}

TEST_F(LazyControlProviderUT, EnsureOffered_WhenAlreadyOffered_DoesNotRepublish)
{
    RecordProperty("Description", "Only the creation publishes the deferred activation, later State Managers do not.");

    TestLazyProvider lazy;
    lazy.attach(control_);
    control_.fire();
    ASSERT_TRUE(lazy.ensureOffered().has_value());
    ASSERT_EQ(FakeProvider::published, 1);

    ASSERT_TRUE(lazy.ensureOffered().has_value());

    EXPECT_EQ(FakeProvider::published, 1);
}

TEST_F(LazyControlProviderUT, Shutdown_DestroysProviderAndDropsLaterEvents)
{
    RecordProperty("Description", "shutdown() destroys the provider; the registered callback stays safe to call.");

    TestLazyProvider lazy;
    lazy.attach(control_);
    ASSERT_TRUE(lazy.ensureOffered().has_value());
    ASSERT_EQ(FakeProvider::alive, 1);

    lazy.shutdown();

    EXPECT_EQ(FakeProvider::alive, 0);
    control_.fire();
    EXPECT_EQ(FakeProvider::published, 0);
}

TEST_F(LazyControlProviderUT, EnsureOffered_AfterShutdown_FailsWithoutCreating)
{
    RecordProperty(
        "Description",
        "A worker still starting a State Manager during shutdown must not offer the service again, as its handlers "
        "would call into the process group manager while it is torn down.");

    TestLazyProvider lazy;
    lazy.attach(control_);
    ASSERT_TRUE(lazy.ensureOffered().has_value());
    lazy.shutdown();

    const auto result = lazy.ensureOffered();

    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(static_cast<ExecErrc>(*result.error()), ExecErrc::kFailed);
    EXPECT_EQ(FakeProvider::create_calls, 1);
    EXPECT_EQ(FakeProvider::alive, 0);
}

TEST_F(LazyControlProviderUT, Destructor_DestroysProvider)
{
    RecordProperty("Description", "The provider does not outlive the object that owns it.");

    {
        TestLazyProvider lazy;
        lazy.attach(control_);
        ASSERT_TRUE(lazy.ensureOffered().has_value());
        ASSERT_EQ(FakeProvider::alive, 1);
    }

    EXPECT_EQ(FakeProvider::alive, 0);
}

// ============================================================================
// Concurrency. These run real threads and are meant to be run under TSan, too.
// ============================================================================

TEST_F(LazyControlProviderUT, EnsureOffered_ConcurrentCallers_CreateExactlyOnce)
{
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "State Managers starting at the same moment create the service exactly once.");

    constexpr int kThreads = 8;
    constexpr int kRepetitions = 200;

    for (int repetition = 0; repetition < kRepetitions; ++repetition)
    {
        FakeProvider::ResetStatics();
        // Stretches the critical section so that the callers really overlap.
        FakeProvider::SetCreateHook([] {
            std::this_thread::yield();
        });

        TestLazyProvider lazy;
        lazy.attach(control_);

        StartGate start_gate{kThreads + 1};
        std::atomic<int> successes{0};
        std::vector<std::thread> threads;
        for (int i = 0; i < kThreads; ++i)
        {
            threads.emplace_back([&] {
                start_gate.arrive_and_wait();
                if (lazy.ensureOffered().has_value())
                {
                    ++successes;
                }
            });
        }
        start_gate.arrive_and_wait();
        for (auto& thread : threads)
        {
            thread.join();
        }

        ASSERT_EQ(successes, kThreads) << "repetition " << repetition;
        ASSERT_EQ(FakeProvider::create_calls, 1) << "repetition " << repetition;
        ASSERT_EQ(FakeProvider::alive, 1) << "repetition " << repetition;
    }
}

TEST_F(LazyControlProviderUT, EnsureOffered_ConcurrentCallersWithOneFailure_RetriesUntilSuccess)
{
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description", "When the first creation fails while others wait, a waiting caller retries and succeeds.");

    constexpr int kThreads = 6;
    constexpr int kRepetitions = 100;

    for (int repetition = 0; repetition < kRepetitions; ++repetition)
    {
        FakeProvider::ResetStatics();
        FakeProvider::failures_left = 1;

        TestLazyProvider lazy;
        lazy.attach(control_);

        StartGate start_gate{kThreads + 1};
        std::atomic<int> successes{0};
        std::atomic<int> failures{0};
        std::vector<std::thread> threads;
        for (int i = 0; i < kThreads; ++i)
        {
            threads.emplace_back([&] {
                start_gate.arrive_and_wait();
                (lazy.ensureOffered().has_value() ? successes : failures)++;
            });
        }
        start_gate.arrive_and_wait();
        for (auto& thread : threads)
        {
            thread.join();
        }

        ASSERT_EQ(failures, 1) << "repetition " << repetition;
        ASSERT_EQ(successes, kThreads - 1) << "repetition " << repetition;
        ASSERT_EQ(FakeProvider::create_calls, 2) << "repetition " << repetition;
        ASSERT_EQ(FakeProvider::alive, 1) << "repetition " << repetition;
    }
}

TEST_F(LazyControlProviderUT, Callback_DuringSlowCreate_IsNotBlocked)
{
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "The main loop's activation callback must not wait for mw::com setup: it returns while Create() is still "
        "running, and its event is published once the provider exists.");

    std::promise<void> create_entered;
    std::promise<void> release_create;
    std::shared_future<void> release = release_create.get_future().share();
    FakeProvider::SetCreateHook([&create_entered, release] {
        create_entered.set_value();
        release.wait_for(kTimeout);
    });

    TestLazyProvider lazy;
    lazy.attach(control_);

    auto offering = std::async(std::launch::async, [&lazy] {
        return lazy.ensureOffered().has_value();
    });
    ASSERT_EQ(create_entered.get_future().wait_for(kTimeout), std::future_status::ready);

    auto callback = std::async(std::launch::async, [this] {
        control_.fire();
    });
    const auto callback_status = callback.wait_for(kTimeout);

    // Release before asserting, so a failure does not leave the offering thread blocked.
    release_create.set_value();
    ASSERT_EQ(callback_status, std::future_status::ready) << "the callback was blocked by Create()";
    callback.get();
    ASSERT_EQ(offering.wait_for(kTimeout), std::future_status::ready);
    EXPECT_TRUE(offering.get());

    EXPECT_EQ(FakeProvider::published, 1);

    control_.fire();
    EXPECT_EQ(FakeProvider::published, 2);
}

TEST_F(LazyControlProviderUT, CallbackWhileOfferingAndShuttingDown_HasNoRaces)
{
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty(
        "Description",
        "The main loop keeps firing the callback while a worker offers and shutdown runs. Whatever the order, no "
        "provider survives shutdown(). Mostly useful under TSan.");

    constexpr int kRepetitions = 100;
    constexpr int kEvents = 200;

    for (int repetition = 0; repetition < kRepetitions; ++repetition)
    {
        FakeProvider::ResetStatics();
        TestLazyProvider lazy;
        lazy.attach(control_);

        StartGate start_gate{4};
        std::thread main_loop([&] {
            start_gate.arrive_and_wait();
            for (int i = 0; i < kEvents; ++i)
            {
                control_.fire();
            }
        });
        std::thread worker([&] {
            start_gate.arrive_and_wait();
            static_cast<void>(lazy.ensureOffered());
        });
        std::thread shutdown([&] {
            start_gate.arrive_and_wait();
            lazy.shutdown();
        });
        start_gate.arrive_and_wait();
        main_loop.join();
        worker.join();
        shutdown.join();

        ASSERT_EQ(FakeProvider::alive, 0) << "repetition " << repetition;
    }
}

}  // namespace
}  // namespace score::mw::lifecycle::internal
