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
#ifndef TESTS_INTEGRATION_CLEAN_EXIT_ALLOWED_FLAG_EXITING_COMPONENTS_HPP
#define TESTS_INTEGRATION_CLEAN_EXIT_ALLOWED_FLAG_EXITING_COMPONENTS_HPP

#include <array>
#include <string>
#include <string_view>

namespace clean_exit_allowed_flag
{
/// @brief A component running exiting_process with one kind of ready condition, and the Run Target that activates it.
struct ExitingComponent
{
    /// @brief Name of the component, also passed to exiting_process as PROCESSIDENTIFIER.
    std::string_view component;
    /// @brief Run Target containing the component and the control client test driver.
    std::string_view run_target;
};

/// @brief One component per ready condition that supports clean_exit_allowed, see config.json.
constexpr std::array<ExitingComponent, 4> kExitingComponents{{
    {"exits_after_process_started", "rt_process_started"},
    {"exits_after_running_reported", "rt_running_reported"},
    {"exits_after_file_state", "rt_file_state"},
    {"exits_after_delay", "rt_delay"},
}};

/// @return File that makes exiting_process deployed as `component` exit with status 0.
inline std::string exitTriggerPath(const std::string_view component)
{
    return std::string{component} + "_exit";
}

/// @return File that exiting_process deployed as `component` creates right before it exits with status 0.
inline std::string exitingPath(const std::string_view component)
{
    return std::string{component} + "_exiting";
}
}  // namespace clean_exit_allowed_flag

#endif  // TESTS_INTEGRATION_CLEAN_EXIT_ALLOWED_FLAG_EXITING_COMPONENTS_HPP
