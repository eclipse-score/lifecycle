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
load("@score_itf//bazel:py_itf_plugin.bzl", "py_itf_plugin")
load("//tests/utils/bazel:integration.bzl", "integration_test")

# Test applications. Both implement the same command line and behavior, see hm_app.cpp.
# hm_app_cpp uses the native C++ Health Monitor, hm_app_rust the Rust one.
cc_binary(
    name = "hm_app_cpp",
    srcs = ["hm_app.cpp"],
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
    srcs = ["hm_app.rs"],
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

# pytest plugin shared by all test modules: one target and one Launch Manager for the
# whole session, see hm_fixtures.py. `--keep-target` keeps the ITF target for the session.
py_library(
    name = "hm_fixtures",
    srcs = ["hm_fixtures.py"],
    deps = ["//tests/utils/testing_utils"],
)

py_itf_plugin(
    name = "hm_plugin",
    enabled_plugins = ["tests.integration.health_monitor.hm_fixtures"],
    plugin_args = ["--keep-target"],
    py_library = ":hm_fixtures",
)

integration_test(
    name = "hm_feature",
    # About 3.5 min of tests plus the start of the container or QEMU and the deployment.
    timeout = "long",
    srcs = [
        "test_checkpoint.py",
        "test_deadline.py",
        "test_liveliness.py",
        "test_logical.py",
        "test_recovery_action.py",
    ],
    binaries = [
        ":hm_app_cpp",
        ":hm_app_rust",
        "//examples/control_application:control_daemon",
        "//examples/control_application:lmcontrol",
        "//score/launch_manager",
        "//tests/utils/test_helper:verification_process",
    ],
    config = ":config.json",
    plugins = [":hm_plugin"],
    target_compatible_with = ["@score_cpp_policies//sanitizers/constraints:no_tsan"],
)
