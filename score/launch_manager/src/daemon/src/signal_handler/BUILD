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
    name = "signal_handler",
    srcs = ["signal_handler.cpp"],
    hdrs = ["signal_handler.hpp"],
    include_prefix = "score/mw/launch_manager/signal_handler",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/signal_handler",
    visibility = [
        "//score/launch_manager/src/daemon:__pkg__",
        "//score/launch_manager/src/daemon/src/process_group_manager:__pkg__",
    ],
    deps = [
        "//score/launch_manager/src/daemon/src/common:constants",
        "//score/launch_manager/src/daemon/src/common:log",
        "//score/launch_manager/src/daemon/src/process_group_manager/details:component_event",
        "//score/launch_manager/src/daemon/src/process_group_manager/details:icomponent_event_publisher_consumer",
        "//score/launch_manager/src/daemon/src/watchdog:iwatchdog",
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/os:errno",
        "@score_baselibs//score/os/utils:signal",
    ],
)

lm_cc_test(
    name = "signal_handler_UT",
    srcs = ["signal_handler_UT.cpp"],
    deps = [
        ":signal_handler",
        "//score/launch_manager/src/daemon/src/process_group_manager/details:component_event",
        "//score/launch_manager/src/daemon/src/process_group_manager/details:icomponent_event_publisher_consumer",
        "//score/launch_manager/src/daemon/src/process_group_manager/details:mock_component_event_queue",
        "//score/launch_manager/src/daemon/src/watchdog:iwatchdog",
        "//score/launch_manager/src/daemon/src/watchdog:mock_critical_error",
        "@googletest//:gtest_main",
        "@score_baselibs//score/os/utils:signal",
        "@score_baselibs//score/os/utils/mocklib:signal_mock",
    ],
)
