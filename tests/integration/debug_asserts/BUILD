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
    name = "debug_assert_probe",
    testonly = True,
    srcs = ["debug_assert_probe.cpp"],
    tags = ["dwyu:skip"],
    deps = [
        # Linked without including its headers to verify that integration_test()
        # pulls in :assertion_handler transitively.
        "//score/launch_manager:lifecycle_cc",
        "@score_baselibs//score/language/futurecpp",
    ],
)

integration_test(
    name = "debug_asserts",
    srcs = ["test.py"],
    binaries = [":debug_assert_probe"],
)
