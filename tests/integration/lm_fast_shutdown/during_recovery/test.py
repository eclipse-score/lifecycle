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
def test_lm_fast_shutdown_during_recovery(
    target, setup_test, assert_test_results, remote_test_dir
):
    """
    Objective: Verifies that a fast shutdown cancels a component recovery and leaves all
    started processes running.

    The control client kills restarting_component, so the launch manager restarts
    it. The restarted instance is never released, so the recovery stays in
    progress. The control client then requests the fast shutdown.

    Expected Behaviour: lm_fast_shutdown() succeeds. The launch manager cancels the recovery and exits
    with exit code 0, and all started components, including the restarted instance
    of restarting_component, keep running without receiving SIGTERM.
    """

    run_fast_shutdown_test(
        target,
        remote_test_dir,
        survivors=["survivor", "restarting_component"],
    )

    assert_test_results({"control_client_test_driver.xml"})
