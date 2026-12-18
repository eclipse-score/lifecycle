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

#ifndef SCORE_LCM_LAZY_CONTROL_PROVIDER
#define SCORE_LCM_LAZY_CONTROL_PROVIDER

#include "score/mw/launch_manager/common/identifier_hash.hpp"
#include "score/mw/launch_manager/common/log.hpp"
#include "score/mw/launch_manager/process_group_manager/icontrol_service.hpp"
#include "score/mw/launch_manager/process_group_manager/irun_target_control.hpp"
#include "score/mw/lifecycle/execution_error.h"
#include "score/mw/lifecycle/run_target_activation_source.hpp"
#include "score/result/result.h"

#include <score/assert.hpp>

#include <memory>
#include <mutex>

namespace score::mw::lifecycle::internal
{

/// @brief Creates the control provider on demand, so mw::com is only used once a State Manager needs it.
/// @details Not copyable or movable, because the activation callback captures `this`.
///
/// @tparam ProviderT A type with a static `Create(IRunTargetControl*)` returning
///                   `Result<std::unique_ptr<ProviderT>>` and a `publishActivationResult()` member,
///                   i.e. a BasicControlProvider.
template <typename ProviderT>
class LazyControlProvider final : public IControlService
{
  public:
    LazyControlProvider() = default;
    ~LazyControlProvider() override = default;

    LazyControlProvider(const LazyControlProvider&) = delete;
    LazyControlProvider(LazyControlProvider&&) = delete;
    LazyControlProvider& operator=(const LazyControlProvider&) = delete;
    LazyControlProvider& operator=(LazyControlProvider&&) = delete;

    /// @brief Remember @p control and forward its activation results to the provider, once it exists.
    /// @details The callback registration is not synchronized in @p control, so this must be called on the main
    ///          thread before ProcessGroupManager::run(), and before the first call of ensureOffered().
    ///          @p control must outlive this object.
    void attach(IRunTargetControl& control) noexcept
    {
        control_ = &control;
        control.registerActiveRunTargetCallback([this](IdentifierHash run_target, RunTargetActivationSource source) {
            publish(run_target, source);
        });
    }

    /// @copydoc IControlService::ensureOffered()
    /// @details On failure no provider is kept, so the next call tries again. Fails after shutdown().
    [[nodiscard]] score::Result<void> ensureOffered() noexcept override
    {
        // Serializes State Managers that start at the same time.
        const std::lock_guard<std::mutex> creation_lock{creation_mutex_};

        if (shut_down_)
        {
            return MakeUnexpected(ExecErrc::kFailed);
        }

        {
            const std::lock_guard<std::mutex> provider_lock{provider_mutex_};
            if (provider_ != nullptr)
            {
                return {};
            }
        }

        SCORE_LANGUAGE_FUTURECPP_ASSERT_MESSAGE(control_ != nullptr, "attach() must be called before ensureOffered()");

        // Without provider_mutex_, so the main loop is not blocked while mw::com is set up.
        auto created = ProviderT::Create(control_);
        if (!created.has_value())
        {
            return MakeUnexpected(static_cast<ExecErrc>(*created.error()));
        }

        const std::lock_guard<std::mutex> provider_lock{provider_mutex_};
        provider_ = std::move(created).value();
        return {};
    }

    /// @brief Destroy the provider, if any, and never offer it again. Later activation results are dropped.
    /// @details Waits for a creation in progress, so no handler of the service runs once this returns.
    void shutdown() noexcept
    {
        const std::scoped_lock lock{creation_mutex_, provider_mutex_};
        shut_down_ = true;
        provider_.reset();
    }

  private:
    void publish(IdentifierHash run_target, RunTargetActivationSource source) noexcept
    {
        const std::lock_guard<std::mutex> provider_lock{provider_mutex_};
        if (provider_ == nullptr)
        {
            LM_LOG_DEBUG() << "No State Manager service offered yet, dropping the activation result";
            return;
        }
        provider_->publishActivationResult(run_target, source);
    }

    /// @brief Set once by attach() on the main thread, before any thread that reads it exists.
    IRunTargetControl* control_{nullptr};

    /// @brief Held for the whole creation, so that only one thread creates the provider.
    std::mutex creation_mutex_;

    /// @brief Guarded by creation_mutex_.
    bool shut_down_{false};

    /// @brief Guards provider_. Never held while the provider is created.
    std::mutex provider_mutex_;
    std::unique_ptr<ProviderT> provider_;
};

}  // namespace score::mw::lifecycle::internal

#endif  // SCORE_LCM_LAZY_CONTROL_PROVIDER
