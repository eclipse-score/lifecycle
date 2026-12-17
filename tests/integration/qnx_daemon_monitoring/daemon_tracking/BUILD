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

# Activates the Run Target with the daemon, checks that it stays tracked, stops it by a Run Target switch,
# restarts it and kills it.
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

# A component that calls procmgr_daemon() is not reported as terminated while it runs, is stopped cleanly on a
# Run Target switch, and its termination when killed starts its recovery.
integration_test(
    name = "qnx_daemon_tracking",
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
