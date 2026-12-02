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
load("@score_baselibs//score/flatbuffers/bazel:codegen.bzl", "generate_cpp")
load("//tests/utils/bazel:unit_test.bzl", "lm_cc_test")

filegroup(
    name = "lm_flatcfg_fbs",
    srcs = ["details/lm_flatcfg.fbs"],
    visibility = ["//visibility:public"],
)

generate_cpp(
    name = "lm_flatcfg_generated",
    output = "details/lm_flatcfg_generated.h",
    schema = "details/lm_flatcfg.fbs",
)

cc_library(
    name = "environment_config",
    srcs = ["environment_config.cpp"],
    hdrs = ["environment_config.hpp"],
    include_prefix = "score/mw/launch_manager/configuration",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/configuration",
    visibility = ["//score:__subpackages__"],
    deps = [
        "@score_baselibs//score/language/futurecpp",
    ],
)

cc_library(
    name = "process_command",
    srcs = ["process_command.cpp"],
    hdrs = ["process_command.hpp"],
    include_prefix = "score/mw/launch_manager/configuration",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/configuration",
    visibility = ["//score:__subpackages__"],
)

lm_cc_test(
    name = "process_command_UT",
    srcs = ["process_command_UT.cpp"],
    deps = [
        ":process_command",
        "@googletest//:gtest_main",
    ],
)

cc_library(
    name = "watchdog_config",
    hdrs = ["watchdog_config.hpp"],
    include_prefix = "score/mw/launch_manager/configuration",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/configuration",
    visibility = ["//score:__subpackages__"],
)

cc_library(
    name = "recovery_action_config",
    hdrs = ["recovery_action_config.hpp"],
    include_prefix = "score/mw/launch_manager/configuration",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/configuration",
    visibility = ["//score:__subpackages__"],
)

cc_library(
    name = "component_config",
    hdrs = ["component_config.hpp"],
    include_prefix = "score/mw/launch_manager/configuration",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/configuration",
    visibility = ["//score:__subpackages__"],
    deps = [
        ":environment_config",
        ":process_command",
        ":recovery_action_config",
    ],
)

cc_library(
    name = "config",
    srcs = ["details/config.cpp"],
    hdrs = ["config.hpp"],
    include_prefix = "score/mw/launch_manager/configuration",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/configuration",
    visibility = ["//score:__subpackages__"],
    deps = [
        ":component_config",
        ":recovery_action_config",
        ":watchdog_config",
    ],
)

lm_cc_test(
    name = "config_UT",
    srcs = ["details/config_UT.cpp"],
    visibility = ["//score:__subpackages__"],
    deps = [
        ":config",
        "@googletest//:gtest_main",
    ],
)

cc_library(
    name = "iconfig_loader",
    hdrs = ["iconfig_loader.hpp"],
    include_prefix = "score/mw/launch_manager/configuration",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/configuration",
    visibility = ["//score:__subpackages__"],
    deps = [
        ":config",
        "@score_baselibs//score/filesystem",
        "@score_baselibs//score/language/futurecpp",
    ],
)

cc_library(
    name = "flatbuffer_type_converters",
    srcs = [
        "details/flatbuffer_type_converters.cpp",
        ":lm_flatcfg_generated",
    ],
    hdrs = ["details/flatbuffer_type_converters.hpp"],
    visibility = ["//score:__subpackages__"],
    deps = [
        ":component_config",
        ":config",
        ":environment_config",
        ":iconfig_loader",
        ":process_command",
        ":recovery_action_config",
        ":watchdog_config",
        "//score/launch_manager/src/daemon/src/common:log",
        "@score_baselibs//score/flatbuffers:flatbufferscpp",
        "@score_baselibs//score/language/futurecpp",
    ],
)

cc_library(
    name = "flatbuffer_config_loader",
    srcs = [
        "details/flatbuffer_config_loader.cpp",
        ":lm_flatcfg_generated",
    ],
    hdrs = ["flatbuffer_config_loader.hpp"],
    include_prefix = "score/mw/launch_manager/configuration",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/configuration",
    visibility = ["//score:__subpackages__"],
    deps = [
        ":component_config",
        ":config",
        ":flatbuffer_type_converters",
        ":iconfig_loader",
        ":watchdog_config",
        "//score/launch_manager/src/daemon/src/common:log",
        "@score_baselibs//score/filesystem",
        "@score_baselibs//score/flatbuffers:flatbufferscpp",
        "@score_baselibs//score/flatbuffers:flatbufferutils",
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/os:errno",
    ],
)

lm_cc_test(
    name = "flatbuffer_type_converters_UT",
    srcs = ["details/flatbuffer_type_converters_UT.cpp"],
    visibility = ["//tests:__subpackages__"],
    deps = [
        ":flatbuffer_type_converters",
        "@googletest//:gtest_main",
        "@score_baselibs//score/flatbuffers:flatbufferscpp",
    ],
)

lm_cc_test(
    name = "flatbuffer_config_loader_UT",
    srcs = ["details/flatbuffer_config_loader_UT.cpp"],
    visibility = ["//tests:__subpackages__"],
    deps = [
        ":flatbuffer_config_loader",
        "@googletest//:gtest_main",
        "@score_baselibs//score/flatbuffers:flatbufferscpp",
    ],
)
