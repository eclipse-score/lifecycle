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
        "comp_req__launch_man__alive_global_switch",
        "comp_req__launch_man__alive_failure",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_global_alive_supervision_flag_enabled_equals_true(
    target, setup_test, assert_test_results, remote_test_dir
):
    """
    Objective: Verifies that the global alive supervision switch is on by default,
    so a component that configures alive supervision is supervised.

    launch_manager.alive_supervision.enabled is not set, so it is true.
    A component configures alive supervision, reports alive notifications and
    then stops reporting them.
    Expected Behaviour: The alive supervision fails, the Launch Manager stops the
    component and activates the fallback Run Target.

    The test enabled_equals_false uses the same component with the switch off.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/config.bin")],
        cwd=str(remote_test_dir),
    )

    assert_test_results({"control_client_test_driver.xml"})
