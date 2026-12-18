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
load("@score_itf//:defs.bzl", "py_itf_test")

# Boots the QNX image in which the Launch Manager is the only process started by
# the startup script and checks that the Startup Run Target came up, that the
# State Manager reached the Running Run Target and that no component inherited a
# file descriptor from the Launch Manager. Unlike `integration_test`, nothing is
# deployed: the image under test is the subject of the test.

_IMAGE = "//tests/utils/environments/x86_64-qnx-lm:qemu_image"

_QEMU_CONFIG = "//tests/utils/environments/x86_64-qnx-lm:qemu_config.json"

py_itf_test(
    name = "qnx_lm_startup",
    srcs = ["test.py"],
    args = [
        "-p attribute_plugin",
        "--qemu-config=$(location {})".format(_QEMU_CONFIG),
        "--qemu-image=$(location {})".format(_IMAGE),
    ],
    data = [
        _IMAGE,
        _QEMU_CONFIG,
    ],
    plugins = ["@score_itf//score/itf/plugins:qemu_plugin"],
    tags = [
        "exclusive",  # The QEMU plugin uses a hardcoded port so we can only run one test at a time.
        "integration",
    ],
    target_compatible_with = select({
        "//config:integration_qemu": [
            "@platforms//cpu:x86_64",
            "@platforms//os:qnx",
        ],
        "//conditions:default": ["@platforms//:incompatible"],
    }),
    deps = ["@score_tooling//python_basics/score_pytest:attribute_plugin"],
)
