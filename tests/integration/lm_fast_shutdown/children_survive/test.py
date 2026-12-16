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
from tests.utils.testing_utils.test_results import assert_test_results
from tests.integration.lm_fast_shutdown.fast_shutdown_helpers import (
    run_fast_shutdown_test,
)
from attribute_plugin import add_test_properties


@add_test_properties(
    partially_verifies=[
        "comp_req__launch_man__fast_shutdown_support",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_lm_fast_shutdown_children_survive(
    target, setup_test, assert_test_results, remote_test_dir
):
    """
    Objective: Verifies that the processes left running after a fast shutdown can still call
    their client libraries.

    After the launch manager exited, the control client calls ILmControl and
    report_running(), and the survivor calls report_running().

    Expected Behaviour: The calls return, with an error where the launch manager is needed, instead of
    crashing or blocking. All components keep running without receiving SIGTERM.
    """

    run_fast_shutdown_test(
        target,
        remote_test_dir,
        survivors=["survivor"],
        called_client_library=["survivor"],
    )

    assert_test_results({"control_client_test_driver.xml"})
