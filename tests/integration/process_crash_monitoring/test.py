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
    fully_verifies=[],
    partially_verifies=[
        "feat_req__lifecycle__monitor_processes",
        "feat_req__lifecycle__recovery_action_support",
        "comp_req__launch_man__ra_comp_switch_rt",
        "comp_req__launch_man__failure_detect",
        "comp_req__launch_man__ra_comp_fallback",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_process_crash_monitoring(
    target, setup_test, assert_test_results, remote_test_dir
):
    """
    Objective: Verifies that the launch manager correctly detects an abnormal
    process termination at runtime and executes a recovery action.

    A process reports running successfully and then crashes after Run Target activation completes.
    Expected Behaviour: Launch manager detects the crash and activates the fallback Run Target.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/config.bin")],
        cwd=str(remote_test_dir),
    )

    assert_test_results(
        {"control_client_test_driver.xml", "process_crashing_on_runtime.xml"}
    )
