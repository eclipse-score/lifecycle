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
#ifndef TESTS_INTEGRATION_ALIVE_ALIVE_OVERFLOW_ALIVE_OVERFLOW_FILES_HPP
#define TESTS_INTEGRATION_ALIVE_ALIVE_OVERFLOW_ALIVE_OVERFLOW_FILES_HPP

#include <string>
#include <string_view>

/// @return File storing how often the component `component` has been started so far.
inline std::string startCountPath(const std::string_view component)
{
    return std::string{component} + "_start_count";
}

/// @return File in which the component `component` stores its pid on every start.
inline std::string pidPath(const std::string_view component)
{
    return std::string{component} + ".pid";
}

#endif  // TESTS_INTEGRATION_ALIVE_ALIVE_OVERFLOW_ALIVE_OVERFLOW_FILES_HPP
