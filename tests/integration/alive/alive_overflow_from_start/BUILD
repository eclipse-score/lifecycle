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
load("//tests/utils/bazel:integration.bzl", "integration_test")

integration_test(
    name = "alive_overflow_from_start",
    srcs = ["test.py"],
    binaries = [
        "//score/launch_manager",
        "//tests/integration/alive/alive_overflow:alive_overflow_process",
        "//tests/integration/alive/alive_overflow_always:control_client_test_driver",
        "//tests/utils/test_helper:fail_test",
    ],
    config = ":config.json",
)
