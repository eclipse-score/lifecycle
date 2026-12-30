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

load("@rules_rust//rust:defs.bzl", "miri_test", "rust_library", "rust_static_library", "rust_test")
load("//tests/utils/bazel:unit_test.bzl", "lm_rust_test")

COMMON_RUST_DEPS = [
    "@score_baselibs//score/allocator",
    "@score_baselibs//score/containers_rust:containers",
    "@score_baselibs//score/thread",
    "@score_baselibs//score/log_rust/score_log",
    "//score/launch_manager:alive_rust",
]

PROC_MACRO_DEPS = [
    "@score_baselibs//score/testing_macros:score_testing_macros",
]

rust_library(
    name = "health_monitoring_lib",
    srcs = glob(
        ["**/*.rs"],
        exclude = ["tests/**"],
    ),
    crate_root = "lib.rs",
    proc_macro_deps = PROC_MACRO_DEPS,
    visibility = ["//score:__subpackages__"],
    deps = COMMON_RUST_DEPS,
)

rust_static_library(
    name = "health_monitoring_lib_ffi",
    srcs = glob(
        ["**/*.rs"],
        exclude = ["tests/**"],
    ),
    crate_name = "health_monitoring_lib",
    crate_root = "lib.rs",
    proc_macro_deps = PROC_MACRO_DEPS,
    visibility = ["//score/health_monitor:__subpackages__"],
    deps = COMMON_RUST_DEPS,
)

rust_static_library(
    name = "health_monitoring_lib_stub_supervisor",
    srcs = glob(
        ["**/*.rs"],
        exclude = ["tests/**"],
    ),
    crate_features = ["stub_supervisor_api_client"],
    crate_root = "lib.rs",
    proc_macro_deps = PROC_MACRO_DEPS,
    visibility = ["//score/health_monitor:__subpackages__"],
    deps = COMMON_RUST_DEPS,
)

rust_test(
    name = "tests",
    crate = ":health_monitoring_lib",
    crate_features = ["stub_supervisor_api_client"],
    rustc_flags = [
        "-C",
        "link-arg=-lm",
        "-C",
        "link-arg=-lc",
    ] + select({
        "@platforms//os:qnx": ["-Clink-arg=-lc++"],
        "@platforms//os:linux": [
            "-Clink-arg=-lrt",
            "-Clink-arg=-lstdc++",
        ],
    }),
    target_compatible_with = [
        "@score_cpp_policies//sanitizers/constraints:no_tsan",
        "@score_cpp_policies//sanitizers/constraints:no_asan",
    ] + select({
        "//config:unit_qemu": ["@platforms//os:linux"],  # see https://github.com/eclipse-score/lifecycle/issues/272
        "//config:unit_host": ["@platforms//os:linux"],  # see https://github.com/eclipse-score/lifecycle/issues/272
        "//conditions:default": ["@platforms//:incompatible"],
    }),
    deps = ["@score_baselibs//score/log_rust/stdout_logger"],
)

# Builds the crate without the stub feature and tests the launch manager alive client.
# Only its tests run: the other tests would start the health monitor without a launch manager.
# The tests run on one thread, because they change the process environment.
rust_test(
    name = "supervisor_client_tests",
    args = [
        "supervisor_api_client::score_supervisor_api_client::tests",
        "--test-threads=1",
    ],
    crate = ":health_monitoring_lib",
    rustc_flags = [
        "-C",
        "link-arg=-lm",
        "-C",
        "link-arg=-lc",
    ] + select({
        "@platforms//os:qnx": ["-Clink-arg=-lc++"],
        "@platforms//os:linux": [
            "-Clink-arg=-lrt",
            "-Clink-arg=-lstdc++",
        ],
    }),
    target_compatible_with = [
        "@score_cpp_policies//sanitizers/constraints:no_tsan",
        "@score_cpp_policies//sanitizers/constraints:no_asan",
    ] + select({
        "//config:unit_qemu": ["@platforms//os:linux"],  # see https://github.com/eclipse-score/lifecycle/issues/272
        "//config:unit_host": ["@platforms//os:linux"],  # see https://github.com/eclipse-score/lifecycle/issues/272
        "//conditions:default": ["@platforms//:incompatible"],
    }),
    deps = ["@score_baselibs//score/log_rust/stdout_logger"],
)

# Builds the library with the stub supervisor client for tests outside the crate.
rust_library(
    name = "health_monitoring_lib_stub",
    testonly = True,
    srcs = glob(
        ["**/*.rs"],
        exclude = ["tests/**"],
    ),
    crate_features = ["stub_supervisor_api_client"],
    crate_name = "health_monitoring_lib",
    crate_root = "lib.rs",
    proc_macro_deps = PROC_MACRO_DEPS,
    deps = COMMON_RUST_DEPS,
)

# Runs only the failure log tests, because they install a global logger of their own.
# The other targets skip them, because each of them is ignored.
rust_test(
    name = "failure_log_tests",
    args = [
        "failure_log_tests::",
        "--ignored",
    ],
    crate = ":health_monitoring_lib",
    crate_features = ["stub_supervisor_api_client"],
    rustc_flags = [
        "-C",
        "link-arg=-lm",
        "-C",
        "link-arg=-lc",
    ] + select({
        "@platforms//os:qnx": ["-Clink-arg=-lc++"],
        "@platforms//os:linux": [
            "-Clink-arg=-lrt",
            "-Clink-arg=-lstdc++",
        ],
    }),
    target_compatible_with = [
        "@score_cpp_policies//sanitizers/constraints:no_tsan",
        "@score_cpp_policies//sanitizers/constraints:no_asan",
    ] + select({
        "//config:unit_qemu": ["@platforms//os:linux"],  # see https://github.com/eclipse-score/lifecycle/issues/272
        "//config:unit_host": ["@platforms//os:linux"],  # see https://github.com/eclipse-score/lifecycle/issues/272
        "//conditions:default": ["@platforms//:incompatible"],
    }),
    deps = ["@score_baselibs//score/log_rust/stdout_logger"],
)

# Counts allocations with its own global allocator, so it is a binary of its own.
# The harness allocates while it runs another test, so the tests run one at a time.
lm_rust_test(
    name = "static_memory_tests",
    srcs = ["tests/static_memory.rs"],
    args = ["--test-threads=1"],
    rustc_flags = [
        "-C",
        "link-arg=-lm",
        "-C",
        "link-arg=-lc",
    ] + select({
        "@platforms//os:qnx": ["-Clink-arg=-lc++"],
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
        ":health_monitoring_lib_stub",
        "@score_baselibs//score/log_rust/score_log",
    ],
)

# Replaces `clock_gettime` of libc with a Linux system call, so it is a binary of its own.
lm_rust_test(
    name = "wall_clock_tests",
    srcs = ["tests/wall_clock.rs"],
    rustc_flags = [
        "-C",
        "link-arg=-lm",
        "-C",
        "link-arg=-lc",
        "-Clink-arg=-lrt",
        "-Clink-arg=-lstdc++",
    ],
    target_compatible_with = [
        "@score_cpp_policies//sanitizers/constraints:no_tsan",
        "@score_cpp_policies//sanitizers/constraints:no_asan",
        "@platforms//os:linux",
    ],
    deps = [
        ":health_monitoring_lib_stub",
        "@score_baselibs//score/log_rust/score_log",
        "@score_crates//:libc",
    ],
)

rust_test(
    name = "loom_tests",
    crate = ":health_monitoring_lib",
    crate_features = ["stub_supervisor_api_client"],
    rustc_flags = [
        "--cfg",
        "loom",
        "-C",
        "link-arg=-lm",
        "-C",
        "link-arg=-lc",
    ] + select({
        "@platforms//os:qnx": ["-Clink-arg=-lc++"],
        "@platforms//os:linux": [
            "-Clink-arg=-lrt",
            "-Clink-arg=-lstdc++",
        ],
    }),
    tags = [
        "loom",
    ],
    target_compatible_with = [
        "@score_cpp_policies//sanitizers/constraints:no_tsan",
        "@score_cpp_policies//sanitizers/constraints:no_asan",
    ] + select({
        "//config:unit_qemu": ["@platforms//os:linux"],
        "//config:unit_host": ["@platforms//os:linux"],
        "//conditions:default": ["@platforms//:incompatible"],
    }),
    deps = [
        "@score_baselibs//score/log_rust/stdout_logger",
        "@score_crates//:loom",
    ],
)

miri_test(
    name = "miri_tests",
    crate = ":tests",
    miri_flags = [
        "-Zmiri-ignore-leaks",
        "-Zmiri-disable-isolation",
        '--cfg=feature="stub_supervisor_api_client"',
    ],
    tags = [
        "miri",
        # The miri rule needs a miri_toolchain that is not registered under the
        # LLVM coverage configuration
        "no-coverage",
    ],
    target_compatible_with = ["@score_cpp_policies//sanitizers/constraints:no_asan"] + select({
        "//config:unit_qemu": ["@platforms//os:linux"],
        "//config:unit_host": ["@platforms//os:linux"],
        "//conditions:default": ["@platforms//:incompatible"],
    }),
)
