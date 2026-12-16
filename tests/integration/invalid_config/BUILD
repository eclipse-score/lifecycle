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
load("@score_baselibs//score/flatbuffers/bazel:tools.bzl", "serialize_buffer")
load("//tests/utils/bazel:integration.bzl", "integration_test")

# `invalid_config.json` using serialize_buffer so that script checks are skipped.
serialize_buffer(
    name = "invalid_config_bin",
    data = "invalid_config.json",
    output = "serialized/invalid_config.bin",
    schema = "//score/launch_manager/src/daemon/src/configuration:lm_flatcfg_fbs",
)

# The test deliberately sets no `config`, the invalid configuration is passed in via `files`.
integration_test(
    name = "invalid_config",
    srcs = ["test.py"],
    binaries = ["//score/launch_manager"],
    files = [":invalid_config_bin"],
)
