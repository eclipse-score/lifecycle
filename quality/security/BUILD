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
load("//tests/utils/bazel:secpol.bzl", "secpol_compile")

exports_files(
    ["capabilities.txt"],
    visibility = ["//tests:__subpackages__"],
)

secpol_compile(
    name = "secpol",
    srcs = ["secpol.txt"],
    out = "secpol.bin",
    # target_compatible_with = ["@platforms//os:linux"],
    visibility = ["//tests:__subpackages__"],
)
