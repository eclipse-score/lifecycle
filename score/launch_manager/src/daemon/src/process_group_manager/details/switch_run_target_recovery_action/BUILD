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
    name = "switch_run_target_recovery_action",
    hdrs = ["switch_run_target_recovery_action.hpp"],
    include_prefix = "score/mw/launch_manager/process_group_manager/details",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/process_group_manager/details",
    visibility = ["//score/launch_manager/src/daemon/src/process_group_manager:__subpackages__"],
    deps = [
        "//score/launch_manager/src/daemon/src/common:identifier_hash",
        "//score/launch_manager/src/daemon/src/process_group_manager/details/global_recovery_action:iglobal_recovery_action",
    ],
)

lm_cc_test(
    name = "switch_run_target_recovery_action_UT",
    srcs = ["switch_run_target_recovery_action_UT.cpp"],
    deps = [
        ":switch_run_target_recovery_action",
        "@googletest//:gtest",
        "@googletest//:gtest_main",
    ],
)
