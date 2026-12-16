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

#ifndef SCORE_MW_LAUNCH_MANAGER_WATCHDOG_WATCHDOG_FACTORY_HPP_INCLUDED
#define SCORE_MW_LAUNCH_MANAGER_WATCHDOG_WATCHDOG_FACTORY_HPP_INCLUDED

#include "score/mw/launch_manager/watchdog/iwatchdog.hpp"

#include <memory>

namespace score::mw::lifecycle::watchdog
{

/// @brief Creates the watchdog used by the Launch Manager.
/// @details Defined by the implementation library selected with the `//config:watchdog_impl` label flag.
/// The implementation can be configured via command-line options, which are placed after "--" on the Launch Manager
/// command line.
///
/// @param argc Number of arguments in argv, including the program name.
/// @param argv Program name followed by the watchdog arguments, terminated by nullptr.
/// @return The watchdog, or nullptr on failure, in which case the Launch Manager exits with a failure.
std::unique_ptr<IWatchdog> createWatchdog(int argc, const char* argv[]);

}  // namespace score::mw::lifecycle::watchdog

#endif  // SCORE_MW_LAUNCH_MANAGER_WATCHDOG_WATCHDOG_FACTORY_HPP_INCLUDED
