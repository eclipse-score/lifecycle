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
#ifndef TESTS_INTEGRATION_COMPONENT_FAILURE_DURING_SWITCH_COMPONENT_FAILURE_FILES_HPP
#define TESTS_INTEGRATION_COMPONENT_FAILURE_DURING_SWITCH_COMPONENT_FAILURE_FILES_HPP

#include <fstream>
#include <string>
#include <string_view>

/// @brief Identifier of the gated component, which keeps the transition to the switch target in progress.
constexpr std::string_view kGatedComponent = "gated";

/// @brief File in which the crashing component stores its pid, so the control client can kill it.
constexpr std::string_view kPidFile = "crashing_component.pid";

/// @return The number stored in `file_path`, or 0 if the file does not exist yet.
inline long readNumber(const std::string_view file_path)
{
    std::ifstream file{std::string{file_path}};
    long number = 0;
    if (file >> number)
    {
        return number;
    }
    return 0;
}

/// @brief Stores `number` in `file_path`. The file is closed before returning.
inline void writeNumber(const std::string_view file_path, const long number)
{
    std::ofstream file{std::string{file_path}};
    file << number;
}

#endif  // TESTS_INTEGRATION_COMPONENT_FAILURE_DURING_SWITCH_COMPONENT_FAILURE_FILES_HPP
