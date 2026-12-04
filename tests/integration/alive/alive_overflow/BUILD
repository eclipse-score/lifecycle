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

package(default_visibility = ["//tests/integration/alive:__subpackages__"])

cc_library(
    name = "alive_overflow_files",
    hdrs = ["alive_overflow_files.hpp"],
)

cc_binary(
    name = "alive_overflow_process",
    srcs = ["alive_overflow_process.cpp"],
    deps = [
        ":alive_overflow_files",
        "//score/launch_manager:alive_cc",
        "//score/launch_manager:lifecycle_cc",
    ],
)

cc_binary(
    name = "control_client_test_driver",
    srcs = ["control_client_test_driver.cpp"],
    deps = [
        ":alive_overflow_files",
        "//score/launch_manager:control_cc",
        "//score/launch_manager:lifecycle_cc",
        "//tests/utils/fixtures:activation",
        "//tests/utils/test_helper",
        "@googletest//:gtest_main",
    ],
)

integration_test(
    name = "alive_overflow",
    srcs = ["test.py"],
    binaries = [
        ":alive_overflow_process",
        ":control_client_test_driver",
        "//score/launch_manager",
        "//tests/utils/test_helper:fail_test",
    ],
    config = ":config.json",
)
