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
load("//tests/utils/bazel:integration.bzl", "integration_test")

cc_binary(
    name = "control_client_test_driver",
    srcs = ["control_client_test_driver.cpp"],
    deps = [
        "//score/launch_manager:control_cc",
        "//score/launch_manager:lifecycle_cc",
        "//tests/utils/test_helper",
        "@googletest//:gtest_main",
    ],
)

cc_binary(
    name = "slow_starting_process",
    srcs = ["slow_starting_process.cpp"],
    visibility = ["//tests/integration/component_activation_timeout:__pkg__"],
    deps = [
        "//score/launch_manager:lifecycle_cc",
    ],
)

integration_test(
    name = "run_target_transition_timeout",
    srcs = ["run_target_transition_timeout.py"],
    binaries = [
        ":control_client_test_driver",
        ":slow_starting_process",
        "//score/launch_manager",
        "//tests/utils/test_helper:verification_process",
    ],
    config = ":run_target_transition_timeout.json",
)
