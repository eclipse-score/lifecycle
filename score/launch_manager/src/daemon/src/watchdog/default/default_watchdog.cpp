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

#include "score/mw/launch_manager/watchdog/default/default_watchdog.hpp"

#include "score/mw/launch_manager/watchdog/watchdog_factory.hpp"

#include <memory>

namespace score::mw::lifecycle::internal::watchdog
{

bool DefaultWatchdog::init() noexcept
{
    return true;
}

void DefaultWatchdog::serviceWatchdog() noexcept
{
}

void DefaultWatchdog::deinit() noexcept
{
}

std::unique_ptr<IWatchdog> createWatchdog(int /*argc*/, const char* /*argv*/[])
{
    return std::make_unique<DefaultWatchdog>();
}

}  // namespace score::mw::lifecycle::internal::watchdog
