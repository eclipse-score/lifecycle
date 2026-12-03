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
load("@rules_python//python:defs.bzl", "py_library")
load("@rules_rust//rust:defs.bzl", "rust_binary")
load("//tests/utils/bazel:integration.bzl", "integration_test")

cc_binary(
    name = "hm_app_cpp",
    srcs = [
        "hm_app.cpp",
        "scenarios.cpp",
        "scenarios.h",
    ],
    linkopts = select({
        "@platforms//os:qnx": ["-lsocket"],
        "@platforms//os:linux": [
            "-lpthread",
            "-lrt",
        ],
    }),
    deps = [
        "//score/health_monitor:health_monitoring_cc",
        "//score/launch_manager:lifecycle_cc",
    ],
)

rust_binary(
    name = "hm_app_rust",
    srcs = [
        "hm_app.rs",
        "scenarios.rs",
    ],
    crate_root = "hm_app.rs",
    rustc_flags = [
        "-C",
        "link-arg=-lm",
        "-C",
        "link-arg=-lc",
    ] + select({
        "@platforms//os:qnx": [
            "-Clink-arg=-lc++",
        ],
        "@platforms//os:linux": [
            "-Clink-arg=-lrt",
            "-Clink-arg=-lstdc++",
        ],
    }),
    target_compatible_with = [
        "@score_cpp_policies//sanitizers/constraints:no_tsan",
        "@score_cpp_policies//sanitizers/constraints:no_asan",
    ],
    deps = [
        "//score/health_monitor:health_monitoring_rust",
        "//score/launch_manager:lifecycle_rust",
        "@score_baselibs//score/log_rust/score_log",
        "@score_baselibs//score/log_rust/stdout_logger",
        "@score_crates//:clap",
        "@score_crates//:signal_hook",
    ],
)

py_library(
    name = "hm_helpers",
    srcs = ["hm_helpers.py"],
    deps = ["//tests/utils/testing_utils"],
)

integration_test(
    name = "hm_feature",
    timeout = "long",
    srcs = [
        "test_checkpoint.py",
        "test_deadline.py",
        "test_liveliness.py",
        "test_logical.py",
        "test_recovery_action.py",
    ],
    # One container or VM and one Launch Manager serve all tests.
    args = ["--keep-target"],
    binaries = [
        ":hm_app_cpp",
        ":hm_app_rust",
        "//examples/control_application:control_daemon",
        "//examples/control_application:lmcontrol",
        "//score/launch_manager",
        "//tests/utils/test_helper:verification_process",
    ],
    config = ":config.json",
    data = ["conftest.py"],
    target_compatible_with = ["@score_cpp_policies//sanitizers/constraints:no_tsan"],
    deps = [":hm_helpers"],
)
