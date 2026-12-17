/********************************************************************************
 * Copyright (c) 2025 Contributors to the Eclipse Foundation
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
#ifndef SAF_DAEMON_ALIVE_MONITOR_IMPL_HPP_INCLUDED
#define SAF_DAEMON_ALIVE_MONITOR_IMPL_HPP_INCLUDED

#include <memory>
#include <thread>

#include "score/mw/launch_manager/alive_monitor/IAliveMonitor.hpp"
#include "score/mw/launch_manager/alive_monitor/details/daemon/CyclicExecutor.hpp"
#include "score/mw/launch_manager/configuration/config.hpp"
#include "score/stop_token.hpp"

namespace score::mw::lifecycle
{

class IRecoveryClient;

namespace internal::saf::daemon
{

using SptrIRecoveryClient = std::shared_ptr<score::mw::lifecycle::IRecoveryClient>;
using UptrCyclicExecutor = std::unique_ptr<score::mw::lifecycle::internal::saf::daemon::CyclicExecutor>;
using OsClock = internal::saf::timers::OsClockInterface;
using configuration::AliveSupervisionConfig;

class AliveMonitorImpl : public IAliveMonitor
{
    static_assert(
        std::is_trivially_copyable_v<AliveSupervisionConfig>,
        "AliveSupervisionConfig is copied to this object since it is trivially copyable. If this changes, it should be "
        "passed by move instead");

  public:
    AliveMonitorImpl(
        SptrIRecoveryClient recovery_client,
        AliveSupervisionConfig config,
        const std::size_t supervised_components);

    /// @brief @see IAliveMonitor definition
    void startMonitoring() noexcept override;

    /// @brief @see IAliveMonitor definition
    void stopMonitoring() noexcept override;

    /// @brief @see IAliveMonitor definition
    [[nodiscard]] ISupervisionFactory& getSupervisionFactory() const noexcept override;

    /// @brief @see IAliveMonitor definition
    [[nodiscard]] bool init() noexcept override;

  private:
    /// @brief Run the AliveMonitor functionality in a cyclic manner until a stop is requested.
    /// @param stop_token Token on which the stop is requested. It also ends the sleep between two cycles.
    bool threadFn(const score::cpp::stop_token& stop_token) noexcept;

    /// @brief Client to send recovery requests to.
    SptrIRecoveryClient recovery_client_{nullptr};
    /// @brief Daemon responsible for alive supervisions.
    UptrCyclicExecutor daemon_{nullptr};
    /// @brief Interface used to retrieve time.
    OsClock os_clock_{};
    /// @brief Parameters for alive supervision.
    AliveSupervisionConfig config_;
    /// @brief Thread in which the alive monitor shall run.
    std::thread alive_monitor_thread_{};
    /// @brief Requests the alive monitor thread to exit its loop, also while it sleeps.
    score::cpp::stop_source stop_source_{};
    /// @brief The number of components that require alive supervision.
    std::size_t supervised_components_;
};

}  // namespace internal::saf::daemon
}  // namespace score::mw::lifecycle

#endif
