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
    name = "ilocal_recovery_action",
    hdrs = ["ilocal_recovery_action.hpp"],
    include_prefix = "score/mw/launch_manager/process_group_manager/details",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/process_group_manager/details",
    visibility = ["//score/launch_manager/src/daemon/src/process_group_manager:__subpackages__"],
    deps = [
        "//score/launch_manager/src/daemon/src/process_group_manager:icomponent",
        "@score_baselibs//score/language/futurecpp",
    ],
)

cc_library(
    name = "mock_local_recovery_action",
    testonly = True,
    hdrs = ["mock_local_recovery_action.hpp"],
    include_prefix = "score/mw/launch_manager/process_group_manager/details",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/process_group_manager/details",
    visibility = ["//score/launch_manager/src/daemon/src/process_group_manager:__subpackages__"],
    deps = [
        ":ilocal_recovery_action",
        "@googletest//:gtest",
        "@googletest//:gtest_main",
    ],
)

cc_library(
    name = "restart_recovery_action",
    hdrs = ["restart_recovery_action.hpp"],
    include_prefix = "score/mw/launch_manager/process_group_manager/details",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/process_group_manager/details",
    visibility = ["//score/launch_manager/src/daemon/src/process_group_manager:__subpackages__"],
    deps = [":ilocal_recovery_action"],
)

lm_cc_test(
    name = "restart_recovery_action_UT",
    srcs = ["restart_recovery_action_UT.cpp"],
    deps = [
        ":restart_recovery_action",
        "//score/launch_manager:error",
        "//score/launch_manager/src/daemon/src/alive_monitor:mock_supervision_factory",
        "//score/launch_manager/src/daemon/src/process_group_manager:mock_component",
        "//score/launch_manager/src/daemon/src/process_group_manager/details:component",
        "//score/launch_manager/src/daemon/src/process_group_manager/details/force_stop_action:mock_force_stop_action",
        "//score/launch_manager/src/daemon/src/process_group_manager/details/ready_condition:mock_ready_condition",
        "//score/launch_manager/src/daemon/src/process_group_manager/details/start_action:mock_start_action",
        "//score/launch_manager/src/daemon/src/process_group_manager/details/stop_action:mock_stop_action",
        "@googletest//:gtest_main",
        "@score_baselibs//score/language/futurecpp",
    ],
)
