# *******************************************************************************
# Copyright (c) 2026 Contributors to the Eclipse Foundation
#
# See the NOTICE file(s) distributed with this work for additional
# information regarding copyright ownership.
#
# This program and the accompanying materials are made available under the
# terms of the Apache License Version 2.0 which is available at
# https://www.apache.org/licenses/LICENSE-2.0
#
# SPDX-License-Identifier: Apache-2.0
# *******************************************************************************
load("@rules_cc//cc:cc_binary.bzl", "cc_binary")
load("@rules_cc//cc:cc_library.bzl", "cc_library")
load("//tests/utils/bazel:integration.bzl", "integration_test")

# Shared between the control client and the crashing component: the file through which the crashing
# component publishes its pid.
cc_library(
    name = "crash_files",
    hdrs = ["crash_files.hpp"],
    visibility = ["//tests/integration/fallback_run_target_failures/component_crash:__subpackages__"],
)

# Component of the fallback Run Target that reports running and then waits to be killed by the control
# client, producing an unexpected termination while the fallback Run Target is active.
cc_binary(
    name = "crashing_component",
    srcs = ["crashing_component.cpp"],
    deps = [
        ":crash_files",
        "//score/launch_manager:lifecycle_cc",
    ],
)

# Drives the scenario: brings up the fallback Run Target, waits until it is active, then kills the
# crashing component and verifies the Launch Manager aborts.
cc_binary(
    name = "control_client_test_driver",
    srcs = ["control_client_test_driver.cpp"],
    deps = [
        ":crash_files",
        "//score/launch_manager:control_cc",
        "//score/launch_manager:lifecycle_cc",
        "//tests/utils/fixtures:activation",
        "//tests/utils/test_helper",
        "//tests/utils/test_helper:crash_process",
        "@googletest//:gtest_main",
    ],
)

# An unexpected termination of a component of the active fallback Run Target makes the Launch Manager
# stop servicing the watchdog (onCriticalError -> abort).
integration_test(
    name = "fallback_run_target_component_crash",
    srcs = ["test.py"],
    binaries = [
        ":control_client_test_driver",
        ":crashing_component",
        "//score/launch_manager",
    ],
    config = ":config.json",
    # TSan reports a data race in the communication dependency (ClientConnection::SwitchToStopState vs.
    # SendWaitReply on client_fd_): https://github.com/eclipse-score/communication/issues/1641
    target_compatible_with = ["@score_cpp_policies//sanitizers/constraints:no_tsan"],
)
