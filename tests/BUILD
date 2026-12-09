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
# QNX security policy of the Launch Manager: compiled into the test images and the rules the
# integration tests check the Launch Manager against (--secpolgenerate). Override to test
# another policy, together with SCORE_SECPOL_TYPE in tests/utils/bazel/constants.bzl if it
# declares another type.
label_flag(
    name = "secpol",
    build_setting_default = "//quality/security:secpol.txt",
    visibility = ["//visibility:public"],
)
