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

#ifndef TESTS_INTEGRATION_HEALTH_MONITOR_SCENARIOS_H
#define TESTS_INTEGRATION_HEALTH_MONITOR_SCENARIOS_H

#include <chrono>

namespace hm_app
{

// Defined in hm_app.cpp.
bool ExitRequested();
bool TakeFaultRequest();
void SleepUnlessExitRequested(std::chrono::milliseconds duration);
// Also writes `<PROCESSIDENTIFIER>.pid`.
bool ReportRunning();
// Writes `<PROCESSIDENTIFIER>.exited`.
bool ReportExited();

// Defined in scenarios.cpp.
// A scenario calls ReportRunning() after it starts its Health Monitor.
// It must notice an exit request well within `shutdown_timeout_ms` in config.json.
// On an exit request it returns ReportExited() while its Health Monitor still exists.

enum class HeartbeatFault
{
    kNone,
    kMissing,
    kTooFrequent,
};

bool RunHeartbeatScenario(HeartbeatFault fault);

enum class DeadlineFault
{
    kNone,
    kTooEarly,
    kNotStopped,
};

bool RunDeadlineScenario(DeadlineFault fault);

enum class LogicFault
{
    kNone,
    kInvalidTransition,
    kUnknownState,
};

bool RunLogicScenario(LogicFault fault);

}  // namespace hm_app

#endif  // TESTS_INTEGRATION_HEALTH_MONITOR_SCENARIOS_H
