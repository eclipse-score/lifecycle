# *******************************************************************************
# Copyright (c) 2025 Contributors to the Eclipse Foundation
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
load("@score_baselibs//score/language/safecpp:toolchain_features.bzl", "COMPILER_WARNING_FEATURES")
load("@score_docs_as_code//:docs.bzl", "docs_bundle")
load("//tests/utils/bazel:unit_test.bzl", "lm_cc_test")

cc_library(
    name = "lifecycle_client",
    include_prefix = "score/mw/lifecycle",
    strip_include_prefix = "/score/launch_manager/src/lifecycle_client/src",
    visibility = ["//score/launch_manager:__subpackages__"],
    deps = [
        ":aasapplicationcontainer",
        ":application",
        ":lifecyclemanager",
        ":report_running",
        ":runapplication",
    ],
)

cc_library(
    name = "applicationcontext",
    srcs = [
        "src/applicationcontext.cpp",
    ],
    hdrs = [
        "src/applicationcontext.h",
    ],
    features = COMPILER_WARNING_FEATURES,
    include_prefix = "score/mw/lifecycle",
    strip_include_prefix = "/score/launch_manager/src/lifecycle_client/src",
    tags = ["FUSA"],
    visibility = ["//score/launch_manager:__subpackages__"],
    deps = ["@score_baselibs//score/mw/log"],
)

cc_library(
    name = "application",
    srcs = [
        "src/application.cpp",
    ],
    hdrs = [
        "src/application.h",
    ],
    features = COMPILER_WARNING_FEATURES,
    include_prefix = "score/mw/lifecycle",
    strip_include_prefix = "/score/launch_manager/src/lifecycle_client/src",
    tags = ["FUSA"],
    visibility = ["//score/launch_manager:__subpackages__"],
    deps = [
        ":applicationcontext",
        "@score_baselibs//score/language/futurecpp",
    ],
)

cc_library(
    name = "aasapplicationcontainer",
    srcs = [
        "src/aasapplicationcontainer.cpp",
    ],
    hdrs = [
        "src/aasapplicationcontainer.h",
        "src/application.h",
        "src/lifecyclemanager.h",
    ],
    features = COMPILER_WARNING_FEATURES,
    include_prefix = "score/mw/lifecycle",
    strip_include_prefix = "/score/launch_manager/src/lifecycle_client/src",
    visibility = ["//score/launch_manager:__subpackages__"],
    deps = [
        ":applicationcontext",
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/os/utils:signal",
    ],
)

cc_library(
    name = "lifecyclemanager",
    srcs = [
        "src/lifecyclemanager.cpp",
    ],
    hdrs = [
        "src/application.h",
        "src/lifecyclemanager.h",
    ],
    features = COMPILER_WARNING_FEATURES,
    include_prefix = "score/mw/lifecycle",
    strip_include_prefix = "/score/launch_manager/src/lifecycle_client/src",
    tags = ["FUSA"],
    visibility = ["//score/launch_manager:__subpackages__"],
    deps = [
        ":applicationcontext",
        ":report_running",
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/mw/log",
        "@score_baselibs//score/mw/log:frontend",
        "@score_baselibs//score/mw/log:log_stream",
        "@score_baselibs//score/os:errno",
        "@score_baselibs//score/os:stdlib",
        "@score_baselibs//score/os/utils:signal",
        "@score_baselibs//score/os/utils:thread",
    ],
)

cc_library(
    name = "runapplication",
    srcs = [
        "src/runapplication.cpp",
    ],
    hdrs = [
        "src/application.h",
        "src/applicationcontext.h",
        "src/lifecyclemanager.h",
        "src/runapplication.h",
    ],
    features = COMPILER_WARNING_FEATURES,
    include_prefix = "score/mw/lifecycle",
    strip_include_prefix = "/score/launch_manager/src/lifecycle_client/src",
    tags = ["FUSA"],
    visibility = ["//score/launch_manager:__subpackages__"],
    deps = [
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/mw/log",
        "@score_baselibs//score/os/utils:signal",
    ],
)

cc_library(
    name = "report_running",
    srcs = ["src/report_running.cpp"],
    hdrs = ["src/report_running.h"],
    features = COMPILER_WARNING_FEATURES,
    include_prefix = "score/mw/lifecycle",
    strip_include_prefix = "/score/launch_manager/src/lifecycle_client/src",
    tags = ["FUSA"],
    visibility = ["//score/launch_manager:__subpackages__"],
    deps = [
        "//score/launch_manager/src/lifecycle_client/src/details:report_running_impl",
    ] + select({
        "//config:debug_asserts_enabled": ["//score/launch_manager/src/daemon/src/common:assertion_handler"],
        "//conditions:default": [],
    }),
)

cc_library(
    name = "report_running_test_lib",
    testonly = True,
    srcs = ["src/report_running.cpp"],
    hdrs = ["src/report_running.h"],
    features = COMPILER_WARNING_FEATURES,
    include_prefix = "score/mw/lifecycle",
    strip_include_prefix = "/score/launch_manager/src/lifecycle_client/src",
    deps = [
        "//score/launch_manager/src/lifecycle_client/src/details:mock_report_running_impl",
    ],
)

lm_cc_test(
    name = "report_running_UT",
    srcs = ["src/report_running_UT.cpp"],
    deps = [
        ":report_running_test_lib",
        "@googletest//:gtest_main",
    ],
)

cc_library(
    name = "mock_application_context",
    testonly = True,
    srcs = [
        "src/mock_application_context.cpp",
    ],
    hdrs = [
        "src/applicationcontext.h",
        "src/mock_application_context.h",
    ],
    features = COMPILER_WARNING_FEATURES,
    include_prefix = "score/mw/lifecycle",
    strip_include_prefix = "/score/launch_manager/src/lifecycle_client/src",
    visibility = ["//score/launch_manager:__subpackages__"],
    deps = ["@googletest//:gtest"],
)

cc_library(
    name = "mock_mw_lifecycle_manager",
    testonly = True,
    srcs = [
        "src/mock_mw_lifecycle_manager.cpp",
    ],
    hdrs = [
        "src/lifecyclemanager.h",
        "src/mock_mw_lifecycle_manager.h",
    ],
    features = COMPILER_WARNING_FEATURES,
    include_prefix = "score/mw/lifecycle",
    strip_include_prefix = "/score/launch_manager/src/lifecycle_client/src",
    visibility = ["//score/launch_manager:__subpackages__"],
    deps = [
        ":applicationcontext",
        ":lifecyclemanager",
        "@googletest//:gtest",
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/os/utils:signal",
    ],
)

cc_library(
    name = "mock_lifecycle",
    testonly = True,
    srcs = [
        "src/mock_lifecycle_manager.cpp",
    ],
    hdrs = [
        "src/application.h",
        "src/lifecyclemanager.h",
        "src/mock_lifecycle_manager.h",
    ],
    features = COMPILER_WARNING_FEATURES,
    include_prefix = "score/mw/lifecycle",
    strip_include_prefix = "/score/launch_manager/src/lifecycle_client/src",
    # Mock bundle for users of the lifecycle client (see //score/launch_manager:mock_lifecycle_cc). It provides
    # deps that only its users include, for example signal_mock.
    tags = ["dwyu:skip"],
    visibility = ["//score/launch_manager:__subpackages__"],
    deps = [
        ":applicationcontext",
        ":mock_application_context",
        ":mock_mw_lifecycle_manager",
        "@googletest//:gtest",
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/os/utils:signal",
        "@score_baselibs//score/os/utils/mocklib:signal_mock",
    ],
)

cc_library(
    name = "mock_application",
    testonly = True,
    hdrs = [
        "src/mock_application.h",
    ],
    features = COMPILER_WARNING_FEATURES,
    include_prefix = "score/mw/lifecycle",
    strip_include_prefix = "/score/launch_manager/src/lifecycle_client/src",
    visibility = ["//score/launch_manager:__subpackages__"],
    deps = [
        ":application",
        "@googletest//:gtest",
    ],
)

cc_library(
    name = "mock_report_running",
    testonly = True,
    srcs = ["src/mock_report_running.cpp"],
    hdrs = [
        "src/mock_report_running.h",
        "src/report_running.h",
    ],
    features = COMPILER_WARNING_FEATURES,
    include_prefix = "score/mw/lifecycle",
    strip_include_prefix = "/score/launch_manager/src/lifecycle_client/src",
    visibility = ["//score/launch_manager:__subpackages__"],
    deps = [
        "@googletest//:gtest",
    ],
)

lm_cc_test(
    name = "lifecycle_mocks_UT",
    srcs = ["src/lifecycle_mocks_UT.cpp"],
    deps = [
        ":runapplication",
        "//score/launch_manager:mock_lifecycle_cc",
        "@googletest//:gtest_main",
    ],
)

lm_cc_test(
    name = "runapplication_UT",
    srcs = ["src/runapplication_UT.cpp"],
    deps = [
        ":mock_lifecycle",
        ":runapplication",
        "@googletest//:gtest_main",
    ],
)

lm_cc_test(
    name = "applicationcontext_UT",
    srcs = ["src/applicationcontext_UT.cpp"],
    deps = [
        ":applicationcontext",
        "@googletest//:gtest_main",
    ],
)

lm_cc_test(
    name = "aasapplicationcontainer_UT",
    srcs = ["src/aasapplicationcontainer_UT.cpp"],
    deps = [
        ":aasapplicationcontainer",
        ":mock_application",
        ":mock_lifecycle",
        "@googletest//:gtest_main",
        "@score_baselibs//score/os/utils:signal",
    ],
)

# lifecyclemanager built against the mocked report_running, to avoid duplicate
# ReportRunningImpl symbols (real vs. mock) when linking statically (e.g. coverage).
cc_library(
    name = "lifecyclemanager_test_lib",
    testonly = True,
    srcs = ["src/lifecyclemanager.cpp"],
    hdrs = [
        "src/application.h",
        "src/lifecyclemanager.h",
    ],
    features = COMPILER_WARNING_FEATURES,
    include_prefix = "score/mw/lifecycle",
    strip_include_prefix = "/score/launch_manager/src/lifecycle_client/src",
    deps = [
        ":applicationcontext",
        ":report_running_test_lib",
        "@score_baselibs//score/language/futurecpp",
        "@score_baselibs//score/mw/log",
        "@score_baselibs//score/mw/log:frontend",
        "@score_baselibs//score/mw/log:log_stream",
        "@score_baselibs//score/os:errno",
        "@score_baselibs//score/os:stdlib",
        "@score_baselibs//score/os/utils:signal",
        "@score_baselibs//score/os/utils:thread",
    ],
)

lm_cc_test(
    name = "lifecyclemanager_UT",
    srcs = ["src/lifecyclemanager_UT.cpp"],
    deps = [
        ":lifecyclemanager_test_lib",
        ":report_running_test_lib",
        "//score/launch_manager/src/lifecycle_client:mock_application",
        "//tests/utils/test_helper:one_shot_event",
        "@googletest//:gtest_main",
        "@score_baselibs//score/os/mocklib:stdlib_mock",
        "@score_baselibs//score/os/utils/mocklib:signal_mock",
    ],
)

docs_bundle(
    name = "docs",
    code_targets = [
        ":lifecycle_client",
    ],
    source_dir = "docs",
    visibility = ["//visibility:public"],
)
