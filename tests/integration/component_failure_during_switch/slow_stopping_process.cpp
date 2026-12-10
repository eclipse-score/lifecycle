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
#include <unistd.h>
#include <atomic>
#include <csignal>
#include <cstdlib>

#include "tests/integration/component_failure_during_switch/component_failure_files.hpp"
#include <score/mw/lifecycle/report_running.h>

namespace
{
std::atomic<bool> g_termination_requested{false};
static_assert(std::atomic<bool>::is_always_lock_free, "g_termination_requested is written from a signal handler");

void onSigterm(int /*signal*/)
{
    g_termination_requested = true;
}
}  // namespace

/// Usage: slow_stopping_process
///
/// Stores its pid in pidFile(kSlowStopping) and reports running. When the launch manager stops it with SIGTERM, it
/// creates terminatingFile(kSlowStopping) but keeps running, until the control client kills it with SIGKILL. This
/// keeps the transition to the switch target in its stopping phase for as long as the control client needs.
int main()
{
    if (std::signal(SIGTERM, onSigterm) == SIG_ERR)
    {
        return EXIT_FAILURE;
    }
    writeNumber(pidFile(kSlowStopping), static_cast<long>(getpid()));

    score::mw::lifecycle::report_running();

    while (!g_termination_requested)
    {
        static_cast<void>(usleep(10000U));
    }
    writeNumber(terminatingFile(kSlowStopping), 1);

    // Expected to be killed by the control client.
    while (true)
    {
        static_cast<void>(pause());
    }
}
