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
load("//tests/utils/bazel:integration.bzl", "integration_test")

cc_binary(
    name = "control_client_test_driver",
    srcs = ["control_client_test_driver.cpp"],
    deps = [
        "//score/launch_manager:control_cc",
        "//score/launch_manager:lifecycle_cc",
        "//tests/utils/fixtures:activation",
        "//tests/utils/test_helper",
        "@googletest//:gtest_main",
        "@score_baselibs//score/filesystem",
        "@score_communication//score/mw/com",
    ],
)

integration_test(
    name = "control_addon_config",
    srcs = ["test.py"],
    binaries = [
        ":control_client_test_driver",
        "//score/launch_manager",
    ],
    config = ":config.json",
    # The regular config of the State Manager has an SHM service type of its own, as mw::com creates its SHM binding
    # only if the regular config contains one.
    mw_com_config_extra_srcs = [
        ":lm_control_addon_config.json",
        ":state_manager_mw_com_config.json",
    ],
)
