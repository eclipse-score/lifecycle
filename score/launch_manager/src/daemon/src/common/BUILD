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
load("@rules_cc//cc:defs.bzl", "cc_library")
load("//tests/utils/bazel:unit_test.bzl", "lm_cc_test")

cc_library(
    name = "assertion_handler",
    srcs = ["assertion_handler.cpp"],
    hdrs = ["assertion_handler.hpp"],
    include_prefix = "score/mw/launch_manager/common",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/common",
    visibility = [
        "//score/health_monitor/src/cpp:__pkg__",
        "//score/launch_manager:__subpackages__",
        "//tests:__subpackages__",
    ],
    deps = ["@score_baselibs//score/language/futurecpp"],
    alwayslink = True,
)

lm_cc_test(
    name = "assertion_handler_UT",
    srcs = ["assertion_handler_UT.cpp"],
    deps = [
        "@googletest//:gtest_main",
        "@score_baselibs//score/language/futurecpp",
    ],
)

cc_library(
    name = "identifier_hash",
    srcs = [
        "identifier_hash.cpp",
    ],
    hdrs = [
        "identifier_hash.hpp",
    ],
    include_prefix = "score/mw/launch_manager/common",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/common",
    visibility = ["//score:__subpackages__"],
    deps = ["@score_baselibs//score/language/futurecpp"],
)

lm_cc_test(
    name = "identifier_hash_UT",
    srcs = ["identifier_hash_UT.cpp"],
    deps = [
        ":identifier_hash",
        "@googletest//:gtest_main",
    ],
)

cc_library(
    name = "init_only_resource",
    srcs = ["init_only_resource.cpp"],
    hdrs = ["init_only_resource.hpp"],
    include_prefix = "score/mw/launch_manager/common",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/common",
    visibility = ["//score/launch_manager/src/daemon:__subpackages__"],
)

lm_cc_test(
    name = "init_only_resource_UT",
    srcs = ["init_only_resource_UT.cpp"],
    deps = [
        ":init_only_resource",
        "@googletest//:gtest_main",
    ],
)

cc_library(
    name = "log",
    hdrs = ["log.hpp"],
    defines = select({
        "//config:lm_use_cout_log": [],
        "//conditions:default": ["LC_LOG_SCORE_MW_LOG"],
    }),
    include_prefix = "score/mw/launch_manager/common",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/common",
    visibility = ["//score:__subpackages__"],
    deps = select({
        "//config:lm_use_cout_log": [],
        "//conditions:default": ["@score_baselibs//score/mw/log"],
    }) + select({
        "//config:assertion_handler_enabled": [":assertion_handler"],
        "//conditions:default": [],
    }) + [
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/mw/log:frontend",
        "@score_baselibs//score/mw/log:log_stream",
    ],
)

cc_library(
    name = "signal_safe_log",
    hdrs = ["signal_safe_log.hpp"],
    include_prefix = "score/mw/launch_manager/common",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/common",
    visibility = ["//score/launch_manager/src/daemon:__subpackages__"],
)

lm_cc_test(
    name = "signal_safe_log_UT",
    srcs = ["signal_safe_log_UT.cpp"],
    deps = [
        ":signal_safe_log",
        "@googletest//:gtest_main",
    ],
)

cc_library(
    name = "constants",
    hdrs = ["constants.hpp"],
    include_prefix = "score/mw/launch_manager/common",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/common",
    visibility = [
        "//score:__subpackages__",
        "//src:__subpackages__",
        "//tests/utils/fixtures:__subpackages__",
    ],
)

cc_library(
    name = "alive_interface_path",
    hdrs = ["alive_interface_path.hpp"],
    include_prefix = "score/mw/launch_manager/common",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/common",
    visibility = ["//score:__subpackages__"],
    deps = [
        ":identifier_hash",
        "@score_baselibs//score/language/futurecpp",
    ],
)

cc_library(
    name = "kernel_trace",
    hdrs = ["kernel_trace.hpp"],
    include_prefix = "score/mw/launch_manager/common",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/common",
    visibility = ["//score:__subpackages__"],
)
