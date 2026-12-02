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
#ifndef TESTS_INTEGRATION_COMPONENT_RESTART_ALIVE_OVERFLOW_ALIVE_OVERFLOW_FILES_HPP
#define TESTS_INTEGRATION_COMPONENT_RESTART_ALIVE_OVERFLOW_ALIVE_OVERFLOW_FILES_HPP

#include <string>
#include <string_view>

/// @brief Identifier of the component that overflows its alive checkpoint buffer.
constexpr std::string_view kOverflowing = "overflowing";

/// @return File the component `component` creates on its 2nd start, i.e. the first restart after the overflow.
/// This start does not report alive and is expected to be stopped by the alive supervision.
inline std::string silentStartPath(const std::string_view component)
{
    return std::string{component} + "_silent_start";
}

#endif  // TESTS_INTEGRATION_COMPONENT_RESTART_ALIVE_OVERFLOW_ALIVE_OVERFLOW_FILES_HPP
