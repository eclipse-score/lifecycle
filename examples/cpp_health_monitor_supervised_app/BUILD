# *******************************************************************************
# Copyright (c) 2025 Contributors to the Eclipse Foundation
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
load("//:defs.bzl", "health_monitor_config")

# The demo verification deploys the file to the etc/ directory of the second app instance.
exports_files(
    ["hmon_config.json"],
    visibility = ["//examples/demo_verification:__pkg__"],
)

# Building this target validates hmon_config.json against the JSON schema.
health_monitor_config(
    name = "hmon_config",
    config = "hmon_config.json",
)

cc_binary(
    name = "cpp_health_monitor_supervised_app",
    srcs = [
        "main.cpp",
    ],
    copts = select({
        "@platforms//os:qnx": [],
        "@platforms//os:linux": [],
    }),
    # The file for -c, at examples/cpp_health_monitor_supervised_app/hmon_config.json under `bazel run`.
    data = ["hmon_config.json"],
    linkopts = select({
        "@platforms//os:qnx": [
            "-lsocket",
        ],
        "@platforms//os:linux": [
            "-lpthread",
            "-lrt",
        ],
    }),
    visibility = ["//visibility:public"],
    deps = [
        "//score/health_monitor:health_monitoring_cc",
        "//score/launch_manager:lifecycle_cc",
    ],
)
