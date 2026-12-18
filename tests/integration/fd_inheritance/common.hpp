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

#ifndef FD_INHERITANCE_COMMON_HPP
#define FD_INHERITANCE_COMMON_HPP

#include <string_view>

// Where the fd_check components of config.json write their results. Keep in sync with the arguments there.

/// Starts in parallel with the State Manager, so it only catches a leak if a spawn overlaps the offering of the
/// control service.
constexpr std::string_view concurrent_results[] = {
    "/tmp/tests/fd_inheritance/fd_check_concurrent_0",
    "/tmp/tests/fd_inheritance/fd_check_concurrent_1",
    "/tmp/tests/fd_inheritance/fd_check_concurrent_2",
    "/tmp/tests/fd_inheritance/fd_check_concurrent_3",
};

/// Starts after the control service is offered, so it catches fds which stay inheritable after that.
constexpr std::string_view late_result = "/tmp/tests/fd_inheritance/fd_check_late";

#endif
