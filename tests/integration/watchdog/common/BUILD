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

# Helpers shared by the watchdog integration tests.
# Only public Launch Manager targets and documented interfaces may be used here.

cc_library(
    name = "heartbeat",
    hdrs = ["heartbeat.hpp"],
    visibility = ["//tests/integration/watchdog:__subpackages__"],
    deps = [
        "@score_communication//score/memory/shared",
    ],
)
