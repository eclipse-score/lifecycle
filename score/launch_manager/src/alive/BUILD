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

cc_library(
    name = "alive",
    srcs = [
        "src/alive.cpp",
    ],
    hdrs = [
        "src/alive.h",
    ],
    include_prefix = "score/mw/lifecycle",
    strip_include_prefix = "/score/launch_manager/src/alive/src",
    visibility = ["//score:__subpackages__"],
    deps = [
        "//score/launch_manager/src/alive/src/details:alive_impl",
        "@score_baselibs//score/language/futurecpp",
    ] + select({
        "//config:debug_asserts_enabled": ["//score/launch_manager/src/daemon/src/common:assertion_handler"],
        "//conditions:default": [],
    }),
)
