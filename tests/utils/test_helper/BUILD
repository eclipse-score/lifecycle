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
load("//tests/utils/bazel:unit_test.bzl", "cc_gtest_unit_test")

exports_files(
    # Export these to allow us to rename the binary if desired
    [
        "reporting_process.cpp",
        "verification_process.cpp",
        "complex_reporting_process.cpp",
        "counting_process.cpp",
        "waiting_process.cpp",
        "simple_supervised_app.cpp",
    ],
    visibility = ["//tests:__subpackages__"],
)

cc_library(
    name = "test_runner",
    hdrs = ["test_runner.hpp"],
    visibility = ["//tests:__subpackages__"],
    deps = [
        "@googletest//:gtest_main",
    ],
)

cc_library(
    name = "arg_parser",
    hdrs = ["arg_parser.hpp"],
    visibility = ["//tests:__subpackages__"],
)

cc_library(
    name = "named_semaphore",
    srcs = ["named_semaphore.cpp"],
    hdrs = ["named_semaphore.hpp"],
    visibility = ["//tests:__subpackages__"],
)

cc_library(
    name = "shm_counter",
    hdrs = ["shm_counter.hpp"],
    visibility = ["//tests:__subpackages__"],
    deps = [
        "@googletest//:gtest_main",
    ],
)

cc_library(
    name = "test_helper",
    srcs = ["test_helper.cpp"],
    hdrs = ["test_helper.hpp"],
    visibility = ["//tests:__subpackages__"],
    deps = [
        ":test_runner",
        "//score/launch_manager/src/lm_control",
        "@googletest//:gtest_main",
    ],
)

cc_library(
    name = "gated_process_helper",
    hdrs = ["gated_process.hpp"],
    visibility = ["//tests:__subpackages__"],
    deps = [
        "//score/launch_manager/src/lm_control",
    ],
)

cc_library(
    name = "process_utils",
    hdrs = ["process_utils.hpp"],
    visibility = ["//tests:__subpackages__"],
)

cc_binary(
    name = "reporting_process",
    srcs = ["reporting_process.cpp"],
    visibility = ["//tests:__subpackages__"],
    deps = [
        ":test_helper",
        "//score/launch_manager:lifecycle_cc",
        "@googletest//:gtest_main",
    ],
)

cc_binary(
    name = "complex_reporting_process",
    srcs = ["complex_reporting_process.cpp"],
    visibility = ["//tests:__subpackages__"],
    deps = [
        ":test_helper",
        "//score/launch_manager:lifecycle_cc",
        "@googletest//:gtest_main",
    ],
)

cc_binary(
    name = "verification_process",
    srcs = ["verification_process.cpp"],
    visibility = ["//tests:__subpackages__"],
    deps = [
        ":test_helper",
    ],
)

cc_binary(
    name = "process_hanging_on_sigterm",
    srcs = ["process_hanging_on_sigterm.cpp"],
    visibility = ["//tests:__subpackages__"],
    deps = [
        ":test_helper",
        "//score/launch_manager:lifecycle_cc",
        "@googletest//:gtest_main",
    ],
)

cc_binary(
    name = "gated_process",
    srcs = ["gated_process.cpp"],
    visibility = ["//tests:__subpackages__"],
    deps = [
        ":gated_process_helper",
        ":test_helper",
        "//score/launch_manager:lifecycle_cc",
    ],
)

cc_binary(
    name = "process_crashing_on_startup_n_times",
    srcs = ["process_crashing_on_startup_n_times.cpp"],
    visibility = ["//tests:__subpackages__"],
    deps = [
        ":test_helper",
        "//score/launch_manager:lifecycle_cc",
        "@googletest//:gtest_main",
    ],
)

cc_binary(
    name = "counting_process",
    srcs = ["counting_process.cpp"],
    visibility = ["//tests:__subpackages__"],
    deps = [
        ":arg_parser",
        ":named_semaphore",
        ":test_helper",
        "//score/launch_manager:lifecycle_cc",
    ],
)

cc_binary(
    name = "simple_supervised_app",
    srcs = ["simple_supervised_app.cpp"],
    visibility = ["//tests:__subpackages__"],
    deps = [
        ":arg_parser",
        "//score/launch_manager:alive_cc",
        "//score/launch_manager:lifecycle_cc",
    ],
)

cc_binary(
    name = "fail_test",
    srcs = ["fail_test.cpp"],
    visibility = ["//tests:__subpackages__"],
    deps = [
        ":test_helper",
    ],
)

cc_binary(
    name = "waiting_process",
    srcs = ["waiting_process.cpp"],
    visibility = ["//tests:__subpackages__"],
    deps = [
        ":arg_parser",
        ":named_semaphore",
        ":test_helper",
    ],
)

cc_library(
    name = "one_shot_event",
    hdrs = ["one_shot_event.hpp"],
    visibility = [
        "//score:__subpackages__",
    ],
)

cc_binary(
    name = "cpu_load_process",
    srcs = ["cpu_load_process.cpp"],
    copts = ["-O2"],
    visibility = [
        "//tests:__subpackages__",
        "//visibility:public",
    ],
    deps = [
        ":arg_parser",
        ":named_semaphore",
        ":test_helper",
        "//score/launch_manager:lifecycle_cc",
    ],
)

cc_library(
    name = "named_semaphore",
    srcs = ["named_semaphore.cpp"],
    hdrs = ["named_semaphore.hpp"],
    visibility = ["//tests:__subpackages__"],
)
