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

/// @brief Identifier of the component overflowing its checkpoint ring buffer
constexpr std::string_view kOverflowing = "overflowing";

/// @return File storing how often the component `id` has been started so far
inline std::string startCountPath(const std::string_view id)
{
    return std::string{id} + "_start_count";
}

/// @return File in which the component `id` stores its pid on every start
inline std::string pidPath(const std::string_view id)
{
    return std::string{id} + ".pid";
}

/// @return File in which the component `id` stores its start count, once it reported running and the first alive
/// indication, i.e. it is not blocked in its checkpoint ring buffer
inline std::string reportingPath(const std::string_view id)
{
    return std::string{id} + "_reporting";
}

/// @return File in which the component `id` stores "<start count> <pid>" of the instance that stopped reporting alive
/// indications on purpose, to show that it is supervised
inline std::string stoppedReportingPath(const std::string_view id)
{
    return std::string{id} + "_stopped_reporting";
}

#endif  // TESTS_INTEGRATION_ALIVE_ALIVE_OVERFLOW_ALIVE_OVERFLOW_FILES_HPP
