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

#ifndef SCORE_MW_LAUNCH_MANAGER_WATCHDOG_DEFAULT_DEFAULT_WATCHDOG_HPP_INCLUDED
#define SCORE_MW_LAUNCH_MANAGER_WATCHDOG_DEFAULT_DEFAULT_WATCHDOG_HPP_INCLUDED

#include "score/mw/launch_manager/watchdog/iwatchdog.hpp"

#include <sys/mman.h>

namespace score::mw::lifecycle::watchdog
{

/// @brief Default watchdog implementation.
class DefaultWatchdog final : public IWatchdog
{
  public:
    DefaultWatchdog() noexcept = default;

    /// @brief Opens the heartbeat shared memory.
    /// @return Whether creation succeeded.
    bool init() noexcept override;

    /// @brief Increments the heartbeat.
    void serviceWatchdog() noexcept override;

    /// @brief Closes the heartbeat shared memory.
    void deinit() noexcept override;

    /// @brief Return the shared memory file descriptor.
    /// @return The shared memory file descriptor,
    ///         or -1 if the watchdog is not initialized.
    int getFd() const noexcept;

  private:
    int fd_ = -1;
    void* ptr_ = MAP_FAILED;
};

}  // namespace score::mw::lifecycle::watchdog

#endif  // SCORE_MW_LAUNCH_MANAGER_WATCHDOG_DEFAULT_DEFAULT_WATCHDOG_HPP_INCLUDED
