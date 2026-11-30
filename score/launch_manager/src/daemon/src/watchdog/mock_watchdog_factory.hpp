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

#ifndef SCORE_MW_LAUNCH_MANAGER_WATCHDOG_MOCK_WATCHDOG_FACTORY_HPP_INCLUDED
#define SCORE_MW_LAUNCH_MANAGER_WATCHDOG_MOCK_WATCHDOG_FACTORY_HPP_INCLUDED

#include "score/mw/launch_manager/watchdog/iwatchdog.hpp"
#include "score/mw/launch_manager/watchdog/watchdog_factory.hpp"

#include <gmock/gmock.h>

#include <atomic>
#include <memory>

namespace score::mw::lifecycle::internal::watchdog
{

/// @brief Reusable gmock mock for createWatchdog(), for use by tests of units that create the watchdog.
class MockWatchdogFactory
{
  public:
    MockWatchdogFactory() noexcept;
    ~MockWatchdogFactory() noexcept;

    MockWatchdogFactory(const MockWatchdogFactory&) = delete;
    MockWatchdogFactory(MockWatchdogFactory&&) = delete;
    MockWatchdogFactory& operator=(const MockWatchdogFactory&) = delete;
    MockWatchdogFactory& operator=(MockWatchdogFactory&&) = delete;

    MOCK_METHOD(std::unique_ptr<IWatchdog>, createWatchdog, (int argc, const char** argv));

    /// @brief Returns the currently alive instance, or nullptr.
    static MockWatchdogFactory* instance() noexcept;

  private:
    static std::atomic<MockWatchdogFactory*> instance_;
};

}  // namespace score::mw::lifecycle::internal::watchdog

#endif  // SCORE_MW_LAUNCH_MANAGER_WATCHDOG_MOCK_WATCHDOG_FACTORY_HPP_INCLUDED
