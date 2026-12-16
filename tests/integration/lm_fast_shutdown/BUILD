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
load("@rules_python//python:defs.bzl", "py_library")

# The tests in the subpackages share this configuration. It installs them to the same
# directory (bin_dir), so each of them sets install_name = "lm_fast_shutdown".
exports_files(
    ["config.json"],
    visibility = ["//tests/integration/lm_fast_shutdown:__subpackages__"],
)

cc_library(
    name = "common",
    hdrs = ["common.hpp"],
    visibility = ["//tests/integration/lm_fast_shutdown:__subpackages__"],
)

cc_binary(
    name = "fast_shutdown_process",
    srcs = ["fast_shutdown_process.cpp"],
    visibility = ["//tests/integration/lm_fast_shutdown:__subpackages__"],
    deps = [
        ":common",
        "//score/launch_manager:lifecycle_cc",
        "//tests/utils/test_helper",
        "//tests/utils/test_helper:arg_parser",
        "//tests/utils/test_helper:gated_process_helper",
    ],
)

py_library(
    name = "fast_shutdown_helpers",
    srcs = ["fast_shutdown_helpers.py"],
    visibility = ["//tests/integration/lm_fast_shutdown:__subpackages__"],
    deps = ["//tests/utils/testing_utils"],
)
