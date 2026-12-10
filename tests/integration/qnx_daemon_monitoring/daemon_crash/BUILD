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

# Shared by abort/ and exit/: activates the Run Target with the crashing daemon, checks that it is tracked, makes it
# crash and expects the recovery to activate the fallback Run Target.
cc_binary(
    name = "control_client_test_driver",
    srcs = ["control_client_test_driver.cpp"],
    target_compatible_with = ["@platforms//os:qnx"],
    visibility = ["//tests/integration/qnx_daemon_monitoring/daemon_crash:__subpackages__"],
    deps = [
        "//score/launch_manager:control_cc",
        "//score/launch_manager:lifecycle_cc",
        "//tests/integration/qnx_daemon_monitoring:daemon_utils",
        "//tests/utils/fixtures:activation",
        "//tests/utils/test_helper",
        "@googletest//:gtest_main",
    ],
)
