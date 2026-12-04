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

# Checks that the Launch Manager can be built by another module with a custom watchdog implementation:
#   bazel build //...

cc_library(
    name = "custom_watchdog",
    srcs = ["custom_watchdog.cpp"],
    visibility = ["@score_lifecycle//config:__pkg__"],
    deps = ["@score_lifecycle//score/launch_manager:watchdog_interface_cc"],
    alwayslink = True,
)

alias(
    name = "launch_manager",
    actual = "@score_lifecycle//score/launch_manager",
)
