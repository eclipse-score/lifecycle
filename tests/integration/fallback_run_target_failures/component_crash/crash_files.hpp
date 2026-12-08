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
#ifndef TESTS_INTEGRATION_FALLBACK_RUN_TARGET_FAILURES_COMPONENT_CRASH_CRASH_FILES_HPP
#define TESTS_INTEGRATION_FALLBACK_RUN_TARGET_FAILURES_COMPONENT_CRASH_CRASH_FILES_HPP

#include <string_view>

/// @brief File in which the crashing component stores its pid, so the control client can kill it once
/// the fallback Run Target is active. Both processes share a working directory.
constexpr std::string_view crashing_component_pid_file = "crashing_component.pid";

#endif  // TESTS_INTEGRATION_FALLBACK_RUN_TARGET_FAILURES_COMPONENT_CRASH_CRASH_FILES_HPP
