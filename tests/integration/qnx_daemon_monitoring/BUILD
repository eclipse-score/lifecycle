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

# Tests that the Launch Manager keeps monitoring processes that detach from it with procmgr_daemon() (QNX only).

# procmgr_daemon() helper and the files shared between the daemon component and the control clients.
cc_library(
    name = "daemon_utils",
    hdrs = ["daemon_utils.hpp"],
    target_compatible_with = ["@platforms//os:qnx"],
    visibility = ["//tests/integration/qnx_daemon_monitoring:__subpackages__"],
)

# Component that calls procmgr_daemon() and reports running. Optionally terminates on request with std::abort()
# ("abort") or exit(EXIT_FAILURE) ("exit").
cc_binary(
    name = "daemon_component",
    srcs = ["daemon_component.cpp"],
    target_compatible_with = ["@platforms//os:qnx"],
    visibility = ["//tests/integration/qnx_daemon_monitoring:__subpackages__"],
    deps = [
        ":daemon_utils",
        "//score/launch_manager:lifecycle_cc",
    ],
)
