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
load("@rules_cc//cc:cc_binary.bzl", "cc_binary")
load("//tests/utils/bazel:integration.bzl", "integration_test")

# Component that never reports running, so the fallback Run Target transition exceeds its
# transition timeout.
cc_binary(
    name = "hanging_process",
    srcs = ["hanging_process.cpp"],
)

# A fallback Run Target transition that times out makes the Launch Manager stop servicing the
# watchdog (onCriticalError -> abort).
integration_test(
    name = "fallback_run_target_activation_timeout",
    srcs = ["test.py"],
    binaries = [
        ":hanging_process",
        "//score/launch_manager",
    ],
    config = ":config.json",
    # TSan reports a data race in the communication dependency (ClientConnection::SwitchToStopState vs.
    # SendWaitReply on client_fd_): https://github.com/eclipse-score/communication/issues/1641
    target_compatible_with = ["@score_cpp_policies//sanitizers/constraints:no_tsan"],
)
