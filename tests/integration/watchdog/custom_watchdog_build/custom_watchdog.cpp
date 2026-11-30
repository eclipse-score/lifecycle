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
#include "score/mw/launch_manager/watchdog/critical_error.hpp"
#include "score/mw/launch_manager/watchdog/iwatchdog.hpp"
#include "score/mw/launch_manager/watchdog/watchdog_factory.hpp"

#include <cstdlib>
#include <iostream>
#include <memory>
#include <string_view>

namespace score::mw::lifecycle::internal::watchdog
{
namespace
{

class CustomWatchdog final : public IWatchdog
{
  public:
    bool init() noexcept override
    {
        std::cout << "CustomWatchdog: init" << std::endl;
        return true;
    }

    void serviceWatchdog() noexcept override
    {
        std::cout << "CustomWatchdog: service" << std::endl;
    }

    void deinit() noexcept override
    {
        std::cout << "CustomWatchdog: deinit" << std::endl;
    }
};

}  // namespace

std::unique_ptr<IWatchdog> createWatchdog(int /*argc*/, const char* /*argv*/[])
{
    return std::make_unique<CustomWatchdog>();
}

void onCriticalError(CriticalErrorType type, std::string_view msg) noexcept
{
    std::cout << "CustomWatchdog: critical error " << toString(type) << ": " << msg << std::endl;
    std::abort();
}

}  // namespace score::mw::lifecycle::internal::watchdog
