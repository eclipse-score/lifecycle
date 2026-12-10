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

# Lets a self-terminating daemon exit with EXIT_FAILURE, then another one crash with SIGABRT, and checks which of
# the terminations start a recovery.
cc_binary(
    name = "control_client_test_driver",
    srcs = ["control_client_test_driver.cpp"],
    target_compatible_with = ["@platforms//os:qnx"],
    deps = [
        "//score/launch_manager:control_cc",
        "//score/launch_manager:lifecycle_cc",
        "//tests/integration/qnx_daemon_monitoring:daemon_utils",
        "//tests/utils/fixtures:activation",
        "//tests/utils/test_helper",
        "@googletest//:gtest_main",
    ],
)

# For a self-terminating component that called procmgr_daemon(EXIT_SUCCESS, ...), exiting with EXIT_FAILURE is an
# expected termination (the Launch Manager observes EXIT_SUCCESS), while crashing with SIGABRT starts its recovery.
integration_test(
    name = "qnx_daemon_self_terminating",
    srcs = ["test.py"],
    binaries = [
        ":control_client_test_driver",
        "//score/launch_manager",
        "//tests/integration/qnx_daemon_monitoring:daemon_component",
        "//tests/utils/test_helper:verification_process",
    ],
    config = ":config.json",
    target_compatible_with = ["@platforms//os:qnx"],
)
