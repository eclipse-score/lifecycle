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
    Objective: Verifies that the launch manager activates the fallback Run Target
    when a component needed by the new Run Target fails during an ongoing Run
    Target transition, and that the failure of a component not needed by the new
    Run Target does not abort the transition.

    Currently, the Run Target Recovery Action is synonymous with the activation
    of the fallback Run Target (see the recovery actions architecture).

    The Run Target Startup contains:
      - crashing_component, configured with the restart recovery action, which
        is used when it fails outside of a transition.
      - crashing_unneeded and slow_stopping, which are not part of
        switch_target. slow_stopping depends on crashing_unneeded and does not
        terminate on SIGTERM, so it keeps the transition to switch_target in its
        stopping phase, with crashing_unneeded still running.

    The Run Target switch_target contains crashing_component and a gated
    component, which keeps the transition in progress because it does not
    report running.

    While the transition to switch_target is stopping slow_stopping, the control
    client kills crashing_unneeded with SIGKILL, then slow_stopping. Once the
    gated component is started, the control client kills crashing_component
    with SIGKILL.

    Expected Behaviour:
      - The failure of crashing_unneeded is ignored, the transition continues
        and starts the gated component.
      - After the failure of crashing_component, the launch manager activates
        the fallback Run Target within 5 s, well before the ready and transition
        timeouts of 30 s expire.
      - The gated component is stopped.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/config.bin")],
        cwd=str(remote_test_dir),
    )

    assert_test_results({"control_client_test_driver.xml"})
