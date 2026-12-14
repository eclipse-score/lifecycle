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

#include "score/mw/launch_manager/watchdog/mock_critical_error.hpp"

#include <gtest/gtest.h>

#include <cstdlib>
#include <iostream>
#include <string>

namespace score::mw::lifecycle::watchdog
{

std::atomic<MockCriticalError*> MockCriticalError::instance_{nullptr};

MockCriticalError::MockCriticalError() noexcept
{
    MockCriticalError* expected{nullptr};
    if (!instance_.compare_exchange_strong(expected, this))
    {
        ADD_FAILURE() << "Only one MockCriticalError instance may be alive at a time";
    }
}

MockCriticalError::~MockCriticalError() noexcept
{
    MockCriticalError* expected{this};
    static_cast<void>(instance_.compare_exchange_strong(expected, nullptr));
}

MockCriticalError* MockCriticalError::instance() noexcept
{
    return instance_.load();
}

[[noreturn]] void onCriticalError(CriticalErrorType type, std::string_view msg) noexcept
{
    // Written to stderr in one piece, so that death tests can match it (EXPECT_DEATH only captures stderr).
    std::cerr << (std::string{"onCriticalError("} + std::string{toString(type)} + "): " + std::string{msg} + "\n");

    MockCriticalError* const mock{MockCriticalError::instance()};
    if (mock == nullptr)
    {
        ADD_FAILURE() << "Unexpected onCriticalError(" << toString(type) << "): " << msg;
    }
    else
    {
        mock->onCriticalError(type, msg);
    }

    // onCriticalError() must not return, so neither does the mock.
    std::abort();
}

}  // namespace score::mw::lifecycle::watchdog
