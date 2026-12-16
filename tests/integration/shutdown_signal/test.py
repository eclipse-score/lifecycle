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
from tests.utils.testing_utils.setup_test import setup_test
from tests.utils.testing_utils.run_test import run_test
from tests.utils.testing_utils.test_results import assert_test_results
from attribute_plugin import add_test_properties


@add_test_properties(
    fully_verifies=[
        "comp_req__launch_man__graceful_p_shutd",
        "comp_req__launch_man__instant_p_shutd",
    ],
    partially_verifies=[
        "feat_req__lifecycle__process_termination",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_shutdown_signal(target, setup_test, assert_test_results, remote_test_dir):
    """
    Objective: Verifies how the Launch Manager shuts a process down, depending on its shutdown_timeout_ms:
    - greater than zero & process terminates after SIGTERM: no SIGKILL is needed.
    - greater than zero & process ignores SIGTERM: SIGKILL is sent after the timeout.
    - zero: SIGKILL is sent right away, without a SIGTERM.

    Expected Behaviour:
    - graceful: received SIGTERM and terminated by itself, i.e. it was not killed.
    - stubborn: received SIGTERM, never terminates by itself, but is gone, so it was SIGKILLed.
    - immediate: is gone without having received a SIGTERM, so it was SIGKILLed right away.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/config.bin")],
        cwd=str(remote_test_dir),
    )

    # Expectation for "shutdown_signal_process.xml" not required as there is no verification in this process
    assert_test_results({"control_client_test_driver.xml"})
