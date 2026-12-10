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

cc_library(
    name = "component_failure_files",
    hdrs = ["component_failure_files.hpp"],
)

cc_binary(
    name = "control_client_test_driver",
    srcs = ["control_client_test_driver.cpp"],
    deps = [
        ":component_failure_files",
        "//score/launch_manager:control_cc",
        "//score/launch_manager:lifecycle_cc",
        "//tests/utils/fixtures:activation",
        "//tests/utils/test_helper",
        "@googletest//:gtest_main",
    ],
)

cc_binary(
    name = "crashing_process",
    srcs = ["crashing_process.cpp"],
    deps = [
        ":component_failure_files",
        "//score/launch_manager:lifecycle_cc",
        "//tests/utils/test_helper:test_runner",
    ],
)

cc_binary(
    name = "slow_stopping_process",
    srcs = ["slow_stopping_process.cpp"],
    deps = [
        ":component_failure_files",
        "//score/launch_manager:lifecycle_cc",
    ],
)

integration_test(
    name = "component_failure_during_switch",
    srcs = ["test.py"],
    binaries = [
        ":control_client_test_driver",
        ":crashing_process",
        ":slow_stopping_process",
        "//score/launch_manager",
        "//tests/utils/test_helper:gated_process",
    ],
    config = ":config.json",
)
