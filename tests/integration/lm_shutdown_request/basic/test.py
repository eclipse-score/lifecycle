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
    partially_verifies=[
        "feat_req__lifecycle__termination_dependency",
        "comp_req__launch_man__launcher_exit_shutdown",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_lm_shutdown_request(target, setup_test, assert_test_results, remote_test_dir):
    """
    Objective: Verifies that the Launch Manager shuts down when the control client
    requests it with ILmControl::lm_shutdown(), in the same way as on SIGTERM: it
    stops all processes it owns in dependency order and then exits.

    The control client activates gated_run_target and then requests the shutdown.
    gated_component depends on the control client. Nothing sends a SIGTERM to the
    launch manager.

    Expected Behaviour: lm_shutdown() succeeds. The launch manager stops
    gated_component, waits until it has exited, then stops the control client and
    exits with exit code 0.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/config.bin")],
        cwd=str(remote_test_dir),
    )

    assert_test_results({"control_client_test_driver.xml"})
