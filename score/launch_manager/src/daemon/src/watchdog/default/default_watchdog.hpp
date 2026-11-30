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

namespace score::mw::lifecycle::internal::watchdog
{

/// @brief Default watchdog implementation.
/// @details Placeholder that does not service any watchdog: all methods are no-ops and init() always succeeds. A
/// proper default implementation will be provided later.
class DefaultWatchdog final : public IWatchdog
{
  public:
    DefaultWatchdog() noexcept = default;

    /// @brief Does nothing.
    /// @return Always true.
    bool init() noexcept override;

    /// @brief Does nothing.
    void serviceWatchdog() noexcept override;

    /// @brief Does nothing.
    void deinit() noexcept override;
};

}  // namespace score::mw::lifecycle::internal::watchdog

#endif  // SCORE_MW_LAUNCH_MANAGER_WATCHDOG_DEFAULT_DEFAULT_WATCHDOG_HPP_INCLUDED
