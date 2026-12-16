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
load("//tests/utils/bazel:integration.bzl", "integration_test", "launch_manager_with_watchdog")

cc_library(
    name = "test_watchdog",
    srcs = ["test_watchdog.cpp"],
    visibility = ["//config:__pkg__"],
    deps = ["//score/launch_manager:watchdog_interface_cc"],
    alwayslink = True,
)

launch_manager_with_watchdog(
    name = "launch_manager",
    watchdog = ":test_watchdog",
)

cc_binary(
    name = "libblock_output.so",
    srcs = ["block_output.c"],
    linkopts = select({
        "@platforms//os:qnx": [],
        "@platforms//os:linux": [
            "-ldl",
            "-lpthread",
        ],
    }),
    linkshared = True,
)

integration_test(
    name = "lm_self_health_check",
    srcs = ["test_lm_self_health_check.py"],
    binaries = [
        ":launch_manager",
        ":libblock_output.so",
        "//examples/control_application:control_daemon",
        "//examples/control_application:lmcontrol",
    ],
    config = ":config.json",
)
