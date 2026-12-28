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
load("//tests/utils/bazel:unit_test.bzl", "lm_cc_test")

cc_library(
    name = "lm_control",
    srcs = [
        "src/details/ilm_control.cpp",
    ],
    hdrs = [
        "src/activation_type.hpp",
        "src/details/lm_control_impl.hpp",
        "src/details/lm_control_service.h",
        "src/fixed_string.hpp",
        "src/ilm_control.hpp",
        "src/run_target_activation_source.hpp",
    ],
    include_prefix = "score/mw/lifecycle",
    strip_include_prefix = "/score/launch_manager/src/lm_control/src",
    visibility = [
        "//score:__subpackages__",
        "//tests:__subpackages__",
    ],
    deps = [
        "//score/launch_manager:error",
        "//score/launch_manager/src/daemon/src/common:log",
        "@score_baselibs//score/concurrency:condition_variable",
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/language/safecpp/scoped_function:copyable_scoped_function",
        "@score_baselibs//score/language/safecpp/scoped_function:scope",
        "@score_baselibs//score/result",
        "@score_communication//score/mw/com",
    ] + select({
        "//config:debug_asserts_enabled": ["//score/launch_manager/src/daemon/src/common:assertion_handler"],
        "//conditions:default": [],
    }),
)

lm_cc_test(
    name = "lm_control_impl_UT",
    srcs = ["src/details/lm_control_impl_UT.cpp"],
    deps = [
        ":lm_control",
        "//score/launch_manager:error",
        "@googletest//:gtest_main",
        "@score_baselibs//score/result",
        "@score_communication//score/mw/com",
    ],
)

lm_cc_test(
    name = "ilm_control_UT",
    srcs = ["src/details/ilm_control_UT.cpp"],
    # The test calls the deprecated activate_run_target(RunTargetName, bool) on purpose.
    copts = ["-Wno-deprecated-declarations"],
    deps = [
        ":lm_control",
        "//score/launch_manager:error",
        "@googletest//:gtest_main",
        "@score_baselibs//score/result",
    ],
)
