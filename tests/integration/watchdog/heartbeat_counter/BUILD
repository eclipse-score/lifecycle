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
load("@rules_cc//cc:defs.bzl", "cc_binary")
load("//tests/utils/bazel:integration.bzl", "integration_test")

cc_binary(
    name = "heartbeat_monitor",
    srcs = ["heartbeat_monitor.cpp"],
    deps = [
        "//score/launch_manager:lifecycle_cc",
        "//tests/integration/watchdog/common:heartbeat",
        "//tests/utils/test_helper:test_runner",
        "@googletest//:gtest_main",
    ],
)

integration_test(
    name = "watchdog_heartbeat_counter",
    srcs = ["test.py"],
    binaries = [
        ":heartbeat_monitor",
        "//score/launch_manager",
    ],
    config = ":config.json",
)
