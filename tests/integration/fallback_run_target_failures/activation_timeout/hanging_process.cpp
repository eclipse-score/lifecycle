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

/// @file hanging_process.cpp
/// @brief Test component that never reports running. Used to make the fallback Run Target
///        transition exceed its configured transition timeout.
///
/// The process stays alive without reporting running, so the Launch Manager keeps the fallback
/// transition in progress until the Run Target transition timeout elapses. A safety alarm
/// terminates the process after 30 s so that it cannot linger if the Launch Manager aborts (via the
/// watchdog reset) before it can stop this component.

#include <unistd.h>

int main()
{
    // Self-terminate after a safety timeout, in case the Launch Manager aborts before stopping us.
    alarm(30U);

    // Never report running: wait for signals (the safety alarm or a stop from the Launch Manager).
    for (;;)
    {
        pause();
    }
}
