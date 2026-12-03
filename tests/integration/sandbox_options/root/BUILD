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
load("@bazel_skylib//rules:expand_template.bzl", "expand_template")
load("//tests/integration/sandbox_options:qnx_rlimits.bzl", "QNX_UNSUPPORTED_RLIMITS")
load("//tests/utils/bazel:integration.bzl", "integration_test")

expand_template(
    name = "sandbox_options_config",
    out = "config.json",
    substitutions = select({
        "@platforms//os:qnx": QNX_UNSUPPORTED_RLIMITS,
        "//conditions:default": {},
    }),
    template = "//tests/integration/sandbox_options:config.in.json",
)

integration_test(
    name = "sandbox_options",
    timeout = "short",
    srcs = ["test.py"],
    binaries = [
        "//tests/integration/sandbox_options:sandbox_options_process_a",
        "//tests/integration/sandbox_options:sandbox_options_process_b",
        "//tests/integration/sandbox_options:sandbox_options_process_c",
        "//score/launch_manager",
        "//tests/utils/test_helper:verification_process",
    ],
    config = ":config.json",
    # Always runs on the image that only enforces the compiled security policy, to test
    # that the policy works (--secpolgenerate is ignored on this image).
    qemu_image = "//tests/utils/environments/x86_64-qnx:qemu_image_enforce",
    # Sanitizers cannot reserve their shadow memory under the RLIMIT_AS configured for the processes.
    target_compatible_with = [
        "@score_cpp_policies//sanitizers/constraints:no_asan",
        "@score_cpp_policies//sanitizers/constraints:no_tsan",
    ],
)
