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

// Watchdog of the Launch Manager for the self health check test.
// It appends each call to the file in TEST_WATCHDOG_LOG as `<monotonic ms> <event>`:
//
//   init pid=<pid>
//   service
//   deinit
//
// Without TEST_WATCHDOG_LOG it does nothing.

#include "score/mw/launch_manager/watchdog/critical_error.hpp"
#include "score/mw/launch_manager/watchdog/iwatchdog.hpp"
#include "score/mw/launch_manager/watchdog/watchdog_factory.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <memory>
#include <string_view>

namespace score::mw::lifecycle::watchdog
{
namespace
{

class TestWatchdog final : public IWatchdog
{
  public:
    TestWatchdog() noexcept
    {
        const char* const path = std::getenv("TEST_WATCHDOG_LOG");
        if (path != nullptr)
        {
            // O_CLOEXEC, so that the components started by the Launch Manager do not inherit it.
            log_fd_ = ::open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
        }
    }

    ~TestWatchdog() noexcept override
    {
        if (log_fd_ >= 0)
        {
            static_cast<void>(::close(log_fd_));
        }
    }

    TestWatchdog(const TestWatchdog&) = delete;
    TestWatchdog(TestWatchdog&&) = delete;
    TestWatchdog& operator=(const TestWatchdog&) = delete;
    TestWatchdog& operator=(TestWatchdog&&) = delete;

    bool init() noexcept override
    {
        char event[32];
        static_cast<void>(std::snprintf(event, sizeof(event), "init pid=%d", static_cast<int>(::getpid())));
        LogEvent(event);
        return true;
    }

    void serviceWatchdog() noexcept override
    {
        LogEvent("service");
    }

    void deinit() noexcept override
    {
        LogEvent("deinit");
    }

  private:
    void LogEvent(const char* event) const noexcept
    {
        if (log_fd_ < 0)
        {
            return;
        }
        timespec now{};
        static_cast<void>(::clock_gettime(CLOCK_MONOTONIC, &now));
        const long long now_ms = static_cast<long long>(now.tv_sec) * 1000LL + now.tv_nsec / 1000000L;
        char line[64];
        const int length = std::snprintf(line, sizeof(line), "%lld %s\n", now_ms, event);
        if ((length > 0) && (static_cast<std::size_t>(length) < sizeof(line)))
        {
            static_cast<void>(::write(log_fd_, line, static_cast<std::size_t>(length)));
        }
    }

    int log_fd_{-1};
};

}  // namespace

std::unique_ptr<IWatchdog> createWatchdog(int /*argc*/, const char* /*argv*/[])
{
    return std::make_unique<TestWatchdog>();
}

[[noreturn]] void onCriticalError(CriticalErrorType type, std::string_view msg) noexcept
{
    std::cerr << "Critical error " << toString(type) << ": " << msg << " - aborting the Launch Manager" << std::endl;
    std::abort();
}

}  // namespace score::mw::lifecycle::watchdog
