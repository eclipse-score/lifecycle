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
        "comp_req__launch_man__rc_clean_exit",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_clean_exit_allowed_flag_equals_true(
    target, setup_test, assert_test_results, remote_test_dir
):
    """
    Objective: Verifies that a clean exit after Ready is not a failure if the
    ready condition sets clean_exit_allowed to true.

    For each ready condition that supports clean_exit_allowed (process_started,
    running_reported, file_state and delay), a component with this ready
    condition and clean_exit_allowed: true becomes ready, and its process then
    exits with status 0.
    Expected Behaviour: The Launch Manager does not activate the fallback Run
    Target.

    The test equals_false uses the same components without clean_exit_allowed.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/config.bin")],
        cwd=str(remote_test_dir),
    )

    assert_test_results({"control_client_test_driver.xml"})
