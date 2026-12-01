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

load("//tests/utils/bazel:secpol.bzl", "secpol_compile")

exports_files(
    ["ecu_logging_config.json"],
    visibility = ["//tests/utils/environments:__subpackages__"],
)

exports_files(
    ["mw_com_config.json"],
    visibility = [
        "//examples/demo_verification:__subpackages__",
        "//score/launch_manager:__subpackages__",
        "//tests/integration:__subpackages__",
    ],
)

# Single compiled policy: system rules for the test environment plus the
# launch manager rules, which are kept in their own source file.
secpol_compile(
    name = "secpol",
    # Order matters: secpolcompile reads the files in order and a type must be
    # declared before it is used, so score_lifecycle_t (declared in the launch
    # manager policy) comes first.
    srcs = [
        "//quality/security:secpol.txt",
        "secpol.txt",
    ],
    out = "secpol.bin",
    visibility = ["//tests:__subpackages__"],
)
