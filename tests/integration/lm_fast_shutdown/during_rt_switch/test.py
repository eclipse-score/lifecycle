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
def test_lm_fast_shutdown_during_rt_switch(
    target, setup_test, assert_test_results, remote_test_dir
):
    """
    Objective: Verifies that a fast shutdown cancels a run target switch and leaves all
    started processes running, as lm_shutdown_during_rt_switch does for SIGTERM.

    The control client starts the activation of gated_run_target. Its
    gated_component is never released, so the activation stays in progress and
    late_component, which depends on it, is never started. The control client then
    requests the fast shutdown.

    Expected Behaviour: lm_fast_shutdown() succeeds. The launch manager cancels the switch and exits
    with exit code 0: late_component is never started, and all started components,
    including gated_component, keep running without receiving SIGTERM.
    """

    run_fast_shutdown_test(
        target,
        remote_test_dir,
        survivors=["survivor", "gated_component"],
        never_started=["late_component"],
    )

    assert_test_results({"control_client_test_driver.xml"})
