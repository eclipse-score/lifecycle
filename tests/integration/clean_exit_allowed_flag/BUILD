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
load("@rules_cc//cc:cc_binary.bzl", "cc_binary")
load("@rules_cc//cc:cc_library.bzl", "cc_library")

package(default_visibility = ["//tests/integration/clean_exit_allowed_flag:__subpackages__"])

cc_library(
    name = "exiting_components",
    hdrs = ["exiting_components.hpp"],
)

cc_binary(
    name = "exiting_process",
    srcs = ["exiting_process.cpp"],
    deps = [
        ":exiting_components",
        "//score/launch_manager:lifecycle_cc",
        "//tests/utils/test_helper:arg_parser",
    ],
)
