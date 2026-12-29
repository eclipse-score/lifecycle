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
#ifndef TESTS_INTEGRATION_GLOBAL_ALIVE_SUPERVISION_FLAG_SUPERVISED_APP_HPP
#define TESTS_INTEGRATION_GLOBAL_ALIVE_SUPERVISION_FLAG_SUPERVISED_APP_HPP

#include <sys/types.h>

#include <fstream>
#include <string>
#include <string_view>

namespace global_alive_supervision_flag
{
/// @brief Executable of "supervised_component", see config.json.
constexpr std::string_view kSupervisedAppName = "simple_supervised_app";

/// @brief Pid file written by simple_supervised_app, see the process_arguments in config.json.
constexpr std::string_view kPidFile = "supervised_app.pid";

/// @return The pid stored in kPidFile, or -1 if it could not be read.
inline pid_t read_supervised_app_pid()
{
    std::ifstream file{std::string{kPidFile}};
    pid_t pid{-1};
    if (!(file >> pid))
    {
        return -1;
    }
    return pid;
}
}  // namespace global_alive_supervision_flag

#endif  // TESTS_INTEGRATION_GLOBAL_ALIVE_SUPERVISION_FLAG_SUPERVISED_APP_HPP
