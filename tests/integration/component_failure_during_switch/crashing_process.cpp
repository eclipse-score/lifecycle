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
#include <cstdlib>
#include <iostream>

#include "tests/integration/component_failure_during_switch/component_failure_files.hpp"
#include "tests/utils/test_helper/test_runner.hpp"
#include <score/mw/lifecycle/report_running.h>

/// Usage: PROCESSIDENTIFIER=<component> crashing_process
///
/// Stores its pid in pidFile(<component>), so the control client can kill it during the transition to the switch
/// target. Then it reports running and stays running until it is killed.
int main()
{
    const char* const component = std::getenv("PROCESSIDENTIFIER");
    if (component == nullptr)
    {
        std::cerr << "PROCESSIDENTIFIER is not set" << std::endl;
        return EXIT_FAILURE;
    }
    writeNumber(pidFile(component), static_cast<long>(getpid()));

    score::mw::lifecycle::report_running();

    // Expected to be killed by the control client.
    TestRunner::WaitForTermination();
    return EXIT_FAILURE;
}
