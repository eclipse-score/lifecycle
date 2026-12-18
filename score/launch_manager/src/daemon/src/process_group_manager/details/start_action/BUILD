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

load("//tests/utils/bazel:unit_test.bzl", "lm_cc_test")

cc_library(
    name = "istart_action",
    hdrs = ["istart_action.hpp"],
    include_prefix = "score/mw/launch_manager/process_group_manager/details",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/process_group_manager/details",
    visibility = ["//score/launch_manager/src/daemon/src/process_group_manager:__subpackages__"],
    deps = [
        "//score/launch_manager/src/daemon/src/process_group_manager:icomponent",
        "//score/launch_manager/src/daemon/src/process_group_manager/details:handle",
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/result",
    ],
)

cc_library(
    name = "mock_start_action",
    testonly = True,
    hdrs = ["mock_start_action.hpp"],
    include_prefix = "score/mw/launch_manager/process_group_manager/details",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/process_group_manager/details",
    visibility = ["//score/launch_manager/src/daemon/src/process_group_manager:__subpackages__"],
    deps = [
        ":istart_action",
        "@googletest//:gtest",
        "@googletest//:gtest_main",
    ],
)

cc_library(
    name = "empty_start_action",
    srcs = ["empty_start_action.cpp"],
    hdrs = ["empty_start_action.hpp"],
    include_prefix = "score/mw/launch_manager/process_group_manager/details/start_action",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/process_group_manager/details/start_action",
    visibility = ["//score/launch_manager/src/daemon/src/process_group_manager:__subpackages__"],
    deps = [
        ":istart_action",
        "//score/launch_manager/src/daemon/src/process_group_manager/details:handle",
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/result",
    ],
)

lm_cc_test(
    name = "empty_start_action_UT",
    srcs = ["empty_start_action_UT.cpp"],
    deps = [
        ":empty_start_action",
        "//score/launch_manager/src/daemon/src/process_group_manager:mock_component",
        "@googletest//:gtest_main",
    ],
)

cc_library(
    name = "process_start_action",
    srcs = ["process_start_action.cpp"],
    hdrs = ["process_start_action.hpp"],
    include_prefix = "score/mw/launch_manager/process_group_manager/details/start_action",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/process_group_manager/details/start_action",
    visibility = ["//score/launch_manager/src/daemon/src/process_group_manager:__subpackages__"],
    deps = [
        ":istart_action",
        "//score/launch_manager:error",
        "//score/launch_manager/src/daemon/src/common:log",
        "//score/launch_manager/src/daemon/src/configuration:component_config",
        "//score/launch_manager/src/daemon/src/osal:ipc_comms",
        "//score/launch_manager/src/daemon/src/osal:return_types",
        "//score/launch_manager/src/daemon/src/process_group_manager:icomponent",
        "//score/launch_manager/src/daemon/src/process_group_manager/details:handle",
        "//score/launch_manager/src/daemon/src/process_group_manager/details/process:iprocess",
        "//score/launch_manager/src/daemon/src/process_group_manager/details/process:safe_process_map",
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/result",
    ],
)

cc_library(
    name = "state_manager_start_action",
    srcs = ["state_manager_start_action.cpp"],
    hdrs = ["state_manager_start_action.hpp"],
    include_prefix = "score/mw/launch_manager/process_group_manager/details/start_action",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/process_group_manager/details/start_action",
    visibility = ["//score/launch_manager/src/daemon/src/process_group_manager:__subpackages__"],
    deps = [
        ":istart_action",
        "//score/launch_manager:error",
        "//score/launch_manager/src/daemon/src/common:identifier_hash",
        "//score/launch_manager/src/daemon/src/common:log",
        "//score/launch_manager/src/daemon/src/process_group_manager:icomponent",
        "//score/launch_manager/src/daemon/src/process_group_manager:icontrol_service",
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/result",
        "@score_baselibs//score/result:error",
    ],
)

lm_cc_test(
    name = "state_manager_start_action_UT",
    srcs = ["state_manager_start_action_UT.cpp"],
    deps = [
        ":mock_start_action",
        ":state_manager_start_action",
        "//score/launch_manager:error",
        "//score/launch_manager/src/daemon/src/process_group_manager:mock_component",
        "//score/launch_manager/src/daemon/src/process_group_manager:mock_control_service",
        "@googletest//:gtest_main",
    ],
)

lm_cc_test(
    name = "process_start_action_UT",
    srcs = ["process_start_action_UT.cpp"],
    deps = [
        ":process_start_action",
        "//score/launch_manager:error",
        "//score/launch_manager/src/daemon/src/process_group_manager:mock_component",
        "//score/launch_manager/src/daemon/src/process_group_manager/details/process:mock_iprocess",
        "//score/launch_manager/src/daemon/src/process_group_manager/details/process:mock_safe_process_map_inserter",
        "@googletest//:gtest_main",
    ],
)
