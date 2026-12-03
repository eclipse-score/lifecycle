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
    name = "libfake_watchdog.so",
    srcs = ["fake_watchdog.c"],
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
        ":libfake_watchdog.so",
        "//examples/control_application:control_daemon",
        "//examples/control_application:lmcontrol",
        "//score/launch_manager",
    ],
    config = ":config.json",
)
