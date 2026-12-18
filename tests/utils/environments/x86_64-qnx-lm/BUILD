# *******************************************************************************
# Copyright (c) 2025 Contributors to the Eclipse Foundation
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

load("@rules_cc//cc:cc_binary.bzl", "cc_binary")
load("@rules_pkg//pkg:mappings.bzl", "pkg_attributes", "pkg_files")
load("@score_rules_imagefs//rules/qnx:ifs.bzl", "qnx_ifs")
load("//:defs.bzl", "launch_manager_config")

# QNX QEMU image in which the Launch Manager is the only process started by
# the startup script. Everything else, including what mw::com depends on, is
# started by the Launch Manager according to launch_manager_config.json.

exports_files(
    ["qemu_config.json"],
    visibility = [
        "//config:__pkg__",
        "//examples:__subpackages__",
        "//tests:__subpackages__",
    ],
)

pkg_files(
    name = "logging_config.json",
    srcs = ["//tests/utils/environments:ecu_logging_config.json"],
    prefix = "/etc",
)

# mw::com looks up its configuration in ./etc relative to the working
# directory, which is / for the Launch Manager.
pkg_files(
    name = "mw_com_config.json",
    srcs = ["//tests/utils/environments:mw_com_config.json"],
    attributes = pkg_attributes(mode = "0444"),
    prefix = "/etc",
)

launch_manager_config(
    name = "lm_config",
    config = ":launch_manager_config.json",
)

pkg_files(
    name = "lm_config_pkg",
    srcs = [":lm_config_lm_bin"],
    attributes = pkg_attributes(mode = "0444"),
    prefix = "/proc/boot",
)

pkg_files(
    name = "launch_manager_pkg",
    srcs = ["//score/launch_manager"],
    attributes = pkg_attributes(mode = "0555"),
    prefix = "/proc/boot",
)

cc_binary(
    name = "state_manager",
    srcs = ["state_manager.cpp"],
    deps = [
        "//score/launch_manager:control_cc",
        "//score/launch_manager:lifecycle_cc",
        "@score_baselibs//score/result",
        "@score_baselibs//score/result:error",
    ],
)

pkg_files(
    name = "state_manager_pkg",
    srcs = [":state_manager"],
    attributes = pkg_attributes(mode = "0555"),
    prefix = "/proc/boot",
)

cc_binary(
    name = "fd_check",
    srcs = ["fd_check.cpp"],
)

pkg_files(
    name = "fd_check_pkg",
    srcs = [":fd_check"],
    attributes = pkg_attributes(mode = "0555"),
    prefix = "/proc/boot",
)

qnx_ifs(
    name = "qemu_image",
    srcs = [
        ":fd_check_pkg",
        ":launch_manager_pkg",
        ":lm_config_pkg",
        ":logging_config.json",
        ":mw_com_config.json",
        ":state_manager_pkg",
    ],
    build_file = ":init.build",
    target_compatible_with = ["@platforms//os:qnx"],
    visibility = [
        "//config:__pkg__",
        "//examples:__subpackages__",
        "//tests:__subpackages__",
    ],
)
