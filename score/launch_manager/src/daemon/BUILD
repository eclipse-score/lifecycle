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
load("@rules_cc//cc:defs.bzl", "cc_binary")
load("//tests/utils/bazel:unit_test.bzl", "lm_cc_test")

cc_library(
    name = "run",
    srcs = ["src/run.cpp"],
    hdrs = ["src/run.hpp"],
    include_prefix = "score/mw/launch_manager",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/",
    visibility = ["//score/launch_manager/src/daemon:__pkg__"],
    deps = [
        "//score/launch_manager/src/daemon/src/alive_monitor:i_alive_monitor",
        "//score/launch_manager/src/daemon/src/alive_monitor/details/daemon:health_monitor_impl",
        "//score/launch_manager/src/daemon/src/common:assertion_handler",
        "//score/launch_manager/src/daemon/src/common:kernel_trace",
        "//score/launch_manager/src/daemon/src/common:log",
        "//score/launch_manager/src/daemon/src/configuration:component_config",
        "//score/launch_manager/src/daemon/src/configuration:config",
        "//score/launch_manager/src/daemon/src/configuration:flatbuffer_config_loader",
        "//score/launch_manager/src/daemon/src/control:control_provider",
        "//score/launch_manager/src/daemon/src/control:lazy_control_provider",
        "//score/launch_manager/src/daemon/src/osal:ipc_comms",
        "//score/launch_manager/src/daemon/src/process_group_manager",
        "//score/launch_manager/src/daemon/src/recovery_client",
        "//score/launch_manager/src/daemon/src/recovery_client:irecovery_client",
        "//score/launch_manager/src/daemon/src/watchdog:iwatchdog",
        "//score/launch_manager/src/lm_control",
        "@score_baselibs//score/filesystem",
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/result",
        "@score_baselibs//score/result:error",
        "@score_communication//score/mw/com",
    ],
)

lm_cc_test(
    name = "run_UT",
    srcs = ["src/run_UT.cpp"],
    deps = [
        ":run",
        "//score/launch_manager/src/daemon/src/configuration:config",
        "//score/launch_manager/src/daemon/src/osal:ipc_comms",
        "//score/launch_manager/src/daemon/src/watchdog:mock_critical_error",
        "//score/launch_manager/src/daemon/src/watchdog:mock_watchdog_factory",
        "@googletest//:gtest_main",
    ],
)

cc_binary(
    name = "launch_manager",
    srcs = ["src/main.cpp"],
    linkopts = select({
        # glibc v2.34 integrated libpthread, libdl, libutil, libanl and librt into libc.
        # However we keep these links to the old libraries for compatibility with older glibc versions.
        "@platforms//os:linux": [
            "-lpthread",
            "-lrt",
        ],
        "//conditions:default": [],
    }),
    visibility = ["//score/launch_manager:__subpackages__"],
    deps = [
        # The binary selects the watchdog implementation. Libraries only depend on the interface (iwatchdog), so that
        # their unit tests can link test doubles. The implementation must set alwayslink = True.
        "//config:watchdog_impl",
        "//score/launch_manager/src/daemon:run",
    ] + select({
        "//config:lm_use_cout_log": [],
        # Enables logMode kRemote: DLT through the datarouter.
        "//conditions:default": [
            "@score_logging//score/mw/log/backend:file",
            "@score_logging//score/mw/log/backend:remote",
        ],
    }),
)
