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

#include "score/mw/launch_manager/watchdog/mock_watchdog_factory.hpp"
#include "score/mw/launch_manager/watchdog/watchdog_factory.hpp"

#include <gtest/gtest.h>

namespace score::mw::lifecycle::watchdog
{

std::atomic<MockWatchdogFactory*> MockWatchdogFactory::instance_{nullptr};

MockWatchdogFactory::MockWatchdogFactory() noexcept
{
    MockWatchdogFactory* expected{nullptr};
    if (!instance_.compare_exchange_strong(expected, this))
    {
        ADD_FAILURE() << "Only one MockWatchdogFactory instance may be alive at a time";
    }
}

MockWatchdogFactory::~MockWatchdogFactory() noexcept
{
    MockWatchdogFactory* expected{this};
    static_cast<void>(instance_.compare_exchange_strong(expected, nullptr));
}

MockWatchdogFactory* MockWatchdogFactory::instance() noexcept
{
    return instance_.load();
}

std::unique_ptr<IWatchdog> createWatchdog(int argc, const char* argv[])
{
    MockWatchdogFactory* const mock{MockWatchdogFactory::instance()};
    if (mock == nullptr)
    {
        ADD_FAILURE() << "Unexpected createWatchdog() without an alive MockWatchdogFactory";
        return nullptr;
    }
    return mock->createWatchdog(argc, argv);
}

}  // namespace score::mw::lifecycle::watchdog
