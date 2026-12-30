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

#ifndef TESTS_INTEGRATION_TERMINAL_COMMON_HPP_
#define TESTS_INTEGRATION_TERMINAL_COMMON_HPP_

#include <string_view>

// The paths must match the "terminal" sandbox options in config.json and the checks in test.py.

/// @brief Symbolic link to the slave side of the pseudo terminal created by pty_provider.
constexpr std::string_view kPtyTerminal = "/tmp/tests/terminal/pty";

/// @brief Regular file created by pty_provider and used as the terminal of terminal_process_file.
constexpr std::string_view kFileTerminal = "/tmp/tests/terminal/file_terminal";

/// @brief Everything pty_provider reads from the master side of the pseudo terminal.
constexpr std::string_view kPtyOutput = "/tmp/tests/terminal/pty_output";

/// @brief Lines that terminal_process writes to its standard output and standard error.
constexpr std::string_view kStdoutMarker = "terminal_process: hello on stdout";
constexpr std::string_view kStderrMarker = "terminal_process: hello on stderr";

#endif  // TESTS_INTEGRATION_TERMINAL_COMMON_HPP_
