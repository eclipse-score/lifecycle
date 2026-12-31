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
load("//tests/utils/bazel:unit_test.bzl", "MOCK_SYSCALLS_WRAPPED_SYMBOLS", "linker_wrap_symbols", "lm_cc_test")

cc_library(
    name = "ipc_if",
    hdrs = [
        "IpcBase.hpp",
        "IpcClient.hpp",
        "IpcServer.hpp",
    ],
    include_prefix = "score/mw/launch_manager/alive_monitor/details/ipc",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/alive_monitor/details/ipc",
    visibility = [
        "//score/launch_manager/src/alive:__subpackages__",
        "//score/launch_manager/src/daemon/src/alive_monitor:__subpackages__",
    ],
    deps = [
        ":ipc_impl",
        "@score_baselibs//score/os/utils/acl",
    ],
    alwayslink = True,
)

cc_library(
    name = "ipc_impl",
    hdrs = [
        "ringbuffer.hpp",
        "socket.hpp",
    ],
    include_prefix = "score/mw/launch_manager/alive_monitor/details/ipc",
    linkopts = select({
        "@platforms//os:qnx": [
            "-lsocket",
        ],
        "@platforms//os:linux": [
            "-lrt",
        ],
    }),
    strip_include_prefix = "/score/launch_manager/src/daemon/src/alive_monitor/details/ipc",
    visibility = [
        "//examples/control_application:__pkg__",
        "//score/launch_manager/src/daemon/src/alive_monitor/details/ifexm:__pkg__",
    ],
)

lm_cc_test(
    name = "ipc_server_UT",
    srcs = ["IpcServer_UT.cpp"],
    deps = [
        ":ipc_if",
        "@googletest//:gtest_main",
        "@score_baselibs//score/os/utils/acl",
        "@score_baselibs//score/os/utils/acl:mock",
    ],
)

lm_cc_test(
    name = "socket_UT",
    srcs = ["socket_UT.cpp"],
    linkopts = linker_wrap_symbols(MOCK_SYSCALLS_WRAPPED_SYMBOLS),
    linkstatic = True,
    deps = [
        ":ipc_impl",
        "//tests/utils/mocks:mock_syscalls",
        "@googletest//:gtest_main",
    ],
)

lm_cc_test(
    name = "ringbuffer_UT",
    srcs = ["ringbuffer_UT.cpp"],
    deps = [
        ":ipc_impl",
        "@googletest//:gtest_main",
    ],
)
