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

# A failed activation during the fallback Run Target transition makes the Launch Manager stop
# servicing the watchdog (onCriticalError -> abort). Both the initial and the fallback Run Target
# depend on components with missing binaries, so no component binary is needed.
integration_test(
    name = "fallback_run_target_activation_failure",
    srcs = ["test.py"],
    binaries = [
        "//score/launch_manager",
    ],
    config = ":config.json",
    # TSan reports a data race in the communication dependency (ClientConnection::SwitchToStopState vs.
    # SendWaitReply on client_fd_): https://github.com/eclipse-score/communication/issues/1641
    target_compatible_with = ["@score_cpp_policies//sanitizers/constraints:no_tsan"],
)
