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
        "feat_req__lifecycle__recovery_action_support",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_component_failure_during_switch(
    target, setup_test, assert_test_results, remote_test_dir
):
    """
    Objective: Verifies that a failure of a component needed by the new Run
    Target during a transition activates the fallback Run Target, while a
    failure of a component not needed by the new Run Target is ignored.

    Run Targets (all contain control_client_test_driver):
      - Startup: crashing_component, crashing_unneeded, slow_stopping
      - switch_target: crashing_component, gated
      - fallback_run_target: no further components

    Components:
      - slow_stopping depends on crashing_unneeded and ignores SIGTERM, so the
        transition stays in its stopping phase with crashing_unneeded running.
      - gated never reports running, so the transition stays in its starting
        phase.

    Transition from Startup to switch_target:
      1. While slow_stopping is stopping, crashing_unneeded is killed.
      2. slow_stopping is killed, the transition continues and starts gated.
      3. crashing_component is killed.

    Expected Behaviour:
      - The failure in step 1 is ignored and gated is started.
      - The failure in step 3 activates fallback_run_target and gated is stopped.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/config.bin")],
        cwd=str(remote_test_dir),
    )

    assert_test_results({"control_client_test_driver.xml"})
