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

# A component that called procmgr_daemon() and then crashes with std::abort() (SIGABRT) is detected as terminated unexpectedly and
# its recovery activates the fallback Run Target.
integration_test(
    name = "qnx_daemon_crash_abort",
    srcs = ["test.py"],
    binaries = [
        "//score/launch_manager",
        "//tests/integration/qnx_daemon_monitoring:daemon_component",
        "//tests/integration/qnx_daemon_monitoring/daemon_crash:control_client_test_driver",
        "//tests/utils/test_helper:verification_process",
    ],
    config = ":config.json",
    target_compatible_with = ["@platforms//os:qnx"],
)
