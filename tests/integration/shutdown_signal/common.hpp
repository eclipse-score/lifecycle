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
#ifndef SCORE_TESTS_INTEGRATION_SHUTDOWN_SIGNAL_COMMON_HPP
#define SCORE_TESTS_INTEGRATION_SHUTDOWN_SIGNAL_COMMON_HPP

#include <array>
#include <string_view>

/// @brief The files a shutdown_signal_process instance writes, which survive the process.
struct ModeFiles
{
    std::string_view name;
    std::string_view pid;
    std::string_view sigterm_received;
    std::string_view exited_gracefully;
};

/// @brief Shut down by SIGTERM & cooperated.
constexpr ModeFiles kGraceful{
    "graceful",
    "graceful_pid",
    "graceful_sigterm_received",
    "graceful_exited_gracefully"};

/// @brief Shut down by SIGTERM & ignored it.
constexpr ModeFiles kStubborn{"stubborn", "stubborn_pid", "stubborn_sigterm_received", "stubborn_exited_gracefully"};

/// @brief Process with a shutdown_timeout_ms = 0.
constexpr ModeFiles kImmediate{
    "immediate",
    "immediate_pid",
    "immediate_sigterm_received",
    "immediate_exited_gracefully"};

constexpr std::array<ModeFiles, 3> kAllModes{{kGraceful, kStubborn, kImmediate}};

#endif  // SCORE_TESTS_INTEGRATION_SHUTDOWN_SIGNAL_COMMON_HPP
