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
    name = "return_types",
    hdrs = ["return_types.hpp"],
    include_prefix = "score/mw/launch_manager/osal",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/osal",
    visibility = ["//score:__subpackages__"],
)

cc_library(
    name = "semaphore",
    srcs = ["details/posix/semaphore.cpp"],
    hdrs = [
        "semaphore.hpp",
    ],
    include_prefix = "score/mw/launch_manager/osal",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/osal",
    visibility = ["//score:__subpackages__"],
    deps = [
        ":return_types",
        "@score_baselibs//score/os:errno",
        "@score_baselibs//score/os:semaphore",
    ],
)

cc_library(
    name = "wait_for_file",
    srcs = ["details/posix/wait_for_file.cpp"],
    hdrs = [
        "wait_for_file.hpp",
    ],
    include_prefix = "score/mw/launch_manager/osal",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/osal",
    visibility = ["//score:__subpackages__"],
    deps = [
        ":ifile_waiter",
        ":return_types",
        "//score/launch_manager/src/daemon/src/configuration:component_config",
        "@score_baselibs//score/concurrency:interruptible_wait",
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/language/safecpp/string_view:zstring_view",
        "@score_baselibs//score/os:errno",
        "@score_baselibs//score/os:stat",
    ],
)

lm_cc_test(
    name = "wait_for_file_UT",
    srcs = ["details/posix/wait_for_file_UT.cpp"],
    deps = [
        ":wait_for_file",
        "//score/launch_manager/src/daemon/src/configuration:component_config",
        "@googletest//:gtest_main",
        "@score_baselibs//score/language/safecpp/string_view:zstring_view",
        "@score_baselibs//score/os:errno",
        "@score_baselibs//score/os:stat",
        "@score_baselibs//score/os/mocklib:stat_mock",
    ],
)

cc_library(
    name = "ifile_waiter",
    hdrs = [
        "ifile_waiter.hpp",
    ],
    include_prefix = "score/mw/launch_manager/osal",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/osal",
    visibility = ["//score:__subpackages__"],
    deps = [
        ":return_types",
        "//score/launch_manager/src/daemon/src/configuration:component_config",
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/language/safecpp/string_view:zstring_view",
    ],
)

cc_library(
    name = "mock_ifile_waiter",
    testonly = True,
    hdrs = ["mock_ifile_waiter.hpp"],
    include_prefix = "score/mw/launch_manager/osal",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/osal",
    visibility = ["//score:__subpackages__"],
    deps = [
        ":ifile_waiter",
        "@googletest//:gtest",
        "@googletest//:gtest_main",
    ],
)

cc_library(
    name = "sys_exit",
    srcs = ["details/posix/sys_exit.cpp"],
    hdrs = ["sys_exit.hpp"],
    include_prefix = "score/mw/launch_manager/osal",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/osal",
    visibility = ["//score:__subpackages__"],
)

cc_library(
    name = "shm_open_anon",
    srcs = select({
        "@platforms//os:linux": ["details/linux/shm_open_anon.cpp"],
        "@platforms//os:qnx": ["details/qnx/shm_open_anon.cpp"],
    }),
    hdrs = ["shm_open_anon.hpp"],
    include_prefix = "score/mw/launch_manager/osal",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/osal",
    visibility = ["//score:__subpackages__"],
)

cc_library(
    name = "num_cores",
    srcs = select({
        "@platforms//os:linux": ["details/linux/num_cores.cpp"],
        "@platforms//os:qnx": ["details/qnx/num_cores.cpp"],
    }),
    hdrs = ["num_cores.hpp"],
    include_prefix = "score/mw/launch_manager/osal",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/osal",
    visibility = ["//score:__subpackages__"],
)

cc_library(
    name = "security_policy",
    srcs = select({
        "@platforms//os:linux": ["details/linux/security_policy.cpp"],
        "@platforms//os:qnx": ["details/qnx/security_policy.cpp"],
    }),
    hdrs = ["security_policy.hpp"],
    include_prefix = "score/mw/launch_manager/osal",
    linkopts = select({
        "@platforms//os:qnx": [
            "-lsecpol",
        ],
        "//conditions:default": [],
    }),
    strip_include_prefix = "/score/launch_manager/src/daemon/src/osal",
    visibility = ["//score:__subpackages__"],
)

cc_library(
    name = "set_affinity",
    srcs = select({
        "@platforms//os:linux": ["details/linux/set_affinity.cpp"],
        "@platforms//os:qnx": ["details/qnx/set_affinity.cpp"],
    }),
    hdrs = ["set_affinity.hpp"],
    include_prefix = "score/mw/launch_manager/osal",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/osal",
    visibility = ["//score:__subpackages__"],
)

cc_library(
    name = "set_groups",
    srcs = select({
        "@platforms//os:linux": ["details/linux/set_groups.cpp"],
        "@platforms//os:qnx": ["details/qnx/set_groups.cpp"],
    }),
    hdrs = ["set_groups.hpp"],
    include_prefix = "score/mw/launch_manager/osal",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/osal",
    visibility = ["//score:__subpackages__"],
)

cc_library(
    name = "ipc_comms",
    hdrs = [
        "ipc_comms.hpp",
    ],
    include_prefix = "score/mw/launch_manager/osal",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/osal",
    visibility = [
        "//score:__subpackages__",
        "//tests:__subpackages__",
    ],
    deps = [
        ":semaphore",
        "//score/launch_manager/src/daemon/src/common:log",
    ],
)

cc_library(
    name = "start_process",
    srcs = select({
        "@platforms//os:linux": ["details/linux/start_process.cpp"],
        "@platforms//os:qnx": ["details/qnx/start_process.cpp"],
    }),
    hdrs = ["start_process.hpp"] + select({
        "@platforms//os:linux": [],
        "@platforms//os:qnx": ["details/qnx/start_process_internal.hpp"],
    }),
    include_prefix = "score/mw/launch_manager/osal",
    linkopts = select({
        "@platforms//os:qnx": ["-lsecpol"],
        "//conditions:default": [],
    }),
    strip_include_prefix = "/score/launch_manager/src/daemon/src/osal",
    visibility = ["//score:__subpackages__"],
    deps = [
        ":ipc_comms",
        ":return_types",
        "//score/launch_manager/src/daemon/src/common:log",
        "//score/launch_manager/src/daemon/src/configuration:component_config",
    ] + select({
        "@platforms//os:linux": [
            ":security_policy",
            ":set_affinity",
            ":set_groups",
            ":sys_exit",
            "//score/launch_manager/src/daemon/src/common:signal_safe_log",
            "//score/launch_manager/src/daemon/src/configuration:environment_config",
            "//score/launch_manager/src/daemon/src/configuration:process_command",
            "@score_baselibs//score/language/futurecpp",
        ],
        "@platforms//os:qnx": [
            "//score/launch_manager/src/daemon/src/common:kernel_trace",
            "@score_baselibs//score/os:errno",
            "@score_baselibs//score/os:fcntl",
            "@score_baselibs//score/os:sched",
            "@score_baselibs//score/os:spawn",
            "@score_baselibs//score/os:unistd",
            "@score_baselibs//score/os/qnx:secpol",
            "@score_baselibs//score/os/qnx:unistd",
            "@score_baselibs//score/os/utils:signal",
        ],
    }),
)

lm_cc_test(
    name = "start_process_linux_UT",
    srcs = ["details/linux/start_process_UT.cpp"],
    linkopts = linker_wrap_symbols(MOCK_SYSCALLS_WRAPPED_SYMBOLS),
    linkstatic = True,
    target_compatible_with = ["@platforms//os:linux"],
    deps = [
        ":start_process",
        "//tests/utils/mocks:mock_syscalls",
        "@googletest//:gtest_main",
    ],
)

lm_cc_test(
    name = "start_process_qnx_UT",
    srcs = ["details/qnx/start_process_UT.cpp"],
    # baselibs provides no abstraction for prlimit() and _umask()
    linkopts = linker_wrap_symbols([
        "prlimit",
        "_umask",
    ]),
    linkstatic = True,
    target_compatible_with = ["@platforms//os:qnx"],
    deps = [
        ":start_process",
        "@googletest//:gtest_main",
        "@score_baselibs//score/os/mocklib:fcntl_mock",
        "@score_baselibs//score/os/mocklib:sched_mock",
        "@score_baselibs//score/os/mocklib:spawn_mock",
        "@score_baselibs//score/os/mocklib:unistd_mock",
        "@score_baselibs//score/os/mocklib/qnx:secpol_mock",
        "@score_baselibs//score/os/mocklib/qnx:unistd_mock",
        "@score_baselibs//score/os/utils/mocklib:signal_mock",
    ],
)

cc_library(
    name = "mock_start_process",
    testonly = True,
    hdrs = ["mock_start_process.hpp"],
    include_prefix = "score/mw/launch_manager/osal",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/osal",
    visibility = ["//score:__subpackages__"],
    deps = [
        ":start_process",
        "@googletest//:gtest",
    ],
)

cc_library(
    name = "osal",
    visibility = ["//score:__subpackages__"],
    deps = [
        ":ipc_comms",
        ":num_cores",
        ":return_types",
        ":security_policy",
        ":semaphore",
        ":set_affinity",
        ":set_groups",
        ":sys_exit",
        ":wait_for_file",
    ],
)

cc_library(
    name = "process_termination_listener",
    hdrs = ["process_termination_listener.hpp"],
    include_prefix = "score/mw/launch_manager/osal",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/osal",
    visibility = ["//score:__subpackages__"],
    deps = [":return_types"],
)

cc_library(
    name = "mock_process_termination_listener",
    testonly = True,
    hdrs = ["mock_process_termination_listener.hpp"],
    include_prefix = "score/mw/launch_manager/osal",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/osal",
    visibility = ["//score:__subpackages__"],
    deps = [
        ":process_termination_listener",
        "@googletest//:gtest",
    ],
)

cc_library(
    name = "ios_handler",
    hdrs = ["ios_handler.hpp"],
    include_prefix = "score/mw/launch_manager/osal",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/osal",
    visibility = ["//score:__subpackages__"],
    deps = [":process_termination_listener"],
)

# Defines IOsHandler::create() for the target OS.
cc_library(
    name = "os_handler",
    srcs = select({
        "@platforms//os:linux": ["details/linux/os_handler_factory.cpp"],
        "@platforms//os:qnx": ["details/qnx/os_handler_factory.cpp"],
    }),
    visibility = ["//score:__subpackages__"],
    deps = [
        ":ios_handler",
        ":process_termination_listener",
    ] + select({
        "@platforms//os:linux": [":linux_os_handler"],
        "@platforms//os:qnx": [":qnx_os_handler"],
    }),
)

cc_library(
    name = "linux_os_handler",
    srcs = ["details/linux/linux_os_handler.cpp"],
    hdrs = ["details/linux/linux_os_handler.hpp"],
    include_prefix = "score/mw/launch_manager/osal",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/osal",
    target_compatible_with = ["@platforms//os:linux"],
    deps = [
        ":ios_handler",
        ":process_termination_listener",
        "//score/launch_manager/src/daemon/src/common:log",
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/os:sys_wait",
    ],
)

lm_cc_test(
    name = "linux_os_handler_UT",
    srcs = ["details/linux/linux_os_handler_UT.cpp"],
    target_compatible_with = ["@platforms//os:linux"],
    deps = [
        ":linux_os_handler",
        ":mock_process_termination_listener",
        "@googletest//:gtest_main",
        "@score_baselibs//score/os/mocklib:sys_wait_mock",
    ],
)

cc_library(
    name = "qnx_os_handler",
    srcs = ["details/qnx/qnx_os_handler.cpp"],
    hdrs = ["details/qnx/qnx_os_handler.hpp"],
    include_prefix = "score/mw/launch_manager/osal",
    strip_include_prefix = "/score/launch_manager/src/daemon/src/osal",
    target_compatible_with = ["@platforms//os:qnx"],
    deps = [
        ":ios_handler",
        ":process_termination_listener",
        "//score/launch_manager/src/daemon/src/common:log",
        "//score/launch_manager/src/daemon/src/watchdog:iwatchdog",
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/os:sys_wait",
        "@score_baselibs//score/os/qnx:channel",
        "@score_baselibs//score/os/qnx:neutrino",
        "@score_baselibs//score/os/qnx:procmgr",
    ],
)

lm_cc_test(
    name = "qnx_os_handler_UT",
    srcs = ["details/qnx/qnx_os_handler_UT.cpp"],
    target_compatible_with = ["@platforms//os:qnx"],
    deps = [
        ":mock_process_termination_listener",
        ":qnx_os_handler",
        "//score/launch_manager/src/daemon/src/watchdog:mock_critical_error",
        "@googletest//:gtest_main",
        "@score_baselibs//score/os/mocklib:sys_wait_mock",
        "@score_baselibs//score/os/mocklib/qnx:channel_mock",
        "@score_baselibs//score/os/mocklib/qnx:neutrino_qnx_mock",
        "@score_baselibs//score/os/mocklib/qnx:procmgr_mock",
    ],
)
