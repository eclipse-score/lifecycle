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
    name = "default_watchdog",
    srcs = [
        "critical_error.cpp",
        "default_watchdog.cpp",
    ],
    hdrs = ["default_watchdog.hpp"],
    include_prefix = "score/mw/launch_manager/watchdog/default",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/watchdog/default",
    visibility = [
        "//config:__pkg__",
        "//score/launch_manager:__subpackages__",
    ],
    deps = [
        "//score/launch_manager/src/daemon/src/common:log",
        "//score/launch_manager/src/daemon/src/watchdog:iwatchdog",
        "@score_communication//score/memory/shared",
    ],
    # onCriticalError() is only referenced by libraries that are linked before this one. Without alwayslink, its
    # object file would not be pulled in, depending on the link order.
    alwayslink = True,
)

lm_cc_test(
    name = "default_watchdog_UT",
    srcs = ["default_watchdog_UT.cpp"],
    deps = [
        ":default_watchdog",
        "@googletest//:gtest_main",
        "@score_communication//score/memory/shared",
        "@score_communication//score/memory/shared:shared_memory_factory_mock",
        "@score_communication//score/memory/shared:shared_memory_resource_mock",
    ],
)
