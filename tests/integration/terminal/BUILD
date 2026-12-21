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
load("//tests/utils/bazel:integration.bzl", "integration_test")

cc_binary(
    name = "pty_provider",
    srcs = [
        "common.hpp",
        "pty_provider.cpp",
    ],
    deps = [
        "//score/launch_manager:lifecycle_cc",
        "//tests/utils/test_helper",
        "//tests/utils/test_helper:test_runner",
        "@googletest//:gtest",
        "@googletest//:gtest_main",
    ],
)

# Two binaries are built from the same source, one for a pseudo terminal and one for a regular file. The
# GTest XML result file name is derived from the executable name, so their results do not collide.
[
    cc_binary(
        name = "terminal_process_{}".format(suffix),
        srcs = [
            "common.hpp",
            "terminal_process.cpp",
        ],
        deps = [
            "//tests/utils/test_helper:test_runner",
            "@googletest//:gtest",
            "@googletest//:gtest_main",
        ],
    )
    for suffix in ("pty", "file")
]

integration_test(
    name = "terminal",
    timeout = "short",
    srcs = ["test.py"],
    binaries = [
        ":pty_provider",
        ":terminal_process_file",
        ":terminal_process_pty",
        "//score/launch_manager",
        "//tests/utils/test_helper:fail_test",
        "//tests/utils/test_helper:verification_process",
    ],
    config = ":config.json",
)
