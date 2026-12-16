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

/// @file crashing_component.cpp
/// @brief Test component of the fallback Run Target. It reports running - so the fallback activation
///        completes and the fallback becomes the active Run Target - stores its pid, and then waits to
///        be killed by the control client. The Launch Manager sees that kill as an unexpected
///        termination of a component of the active fallback Run Target and escalates to a watchdog
///        reset.

#include <unistd.h>
#include <fstream>
#include <string>

#include "tests/integration/fallback_run_target_failures/component_crash/crash_files.hpp"
#include <score/mw/lifecycle/report_running.h>

int main()
{
    // Safety net: do not linger if something prevents the control client from killing us.
    alarm(30U);

    // Publish our pid so the control client can kill us once the fallback Run Target is active.
    {
        std::ofstream pid_file{std::string{crashing_component_pid_file}};
        pid_file << getpid();
    }

    score::mw::lifecycle::report_running();

    // Stay running until the control client kills us.
    for (;;)
    {
        pause();
    }
}
