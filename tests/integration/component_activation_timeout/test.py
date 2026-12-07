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
        "comp_req__launch_man__comp_activate_tout",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_component_activation_timeout(
    target, setup_test, assert_test_results, remote_test_dir
):
    """
    Objective: Verifies that the Launch Manager considers a component activation failed
    when the component does not reach its Ready State within the component's
    `ready_timeout_ms`.

    Expected Behaviour: the activation of "run_target_slow_component" is never reported
    as successful.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/config.bin")],
        cwd=str(remote_test_dir),
    )

    # The managed processes perform no verification of their own, the control daemon
    # asserts the outcome.
    assert_test_results({"control_client_test_driver.xml"})
