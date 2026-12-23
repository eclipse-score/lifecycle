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
        "comp_req__launch_man__ra_comp_failed_esc",
        "comp_req__launch_man__ra_comp_failure_switch",
        "comp_req__launch_man__rt_activate_tout",
        "comp_req__launch_man__ra_rt_failed_esc",
    ],
    partially_verifies=[
        "feat_req__lifecycle__recovery_action_support",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_run_target_recovery_action(
    target, setup_test, assert_test_results, remote_test_dir
):
    """
    Objective: Verifies that the Launch Manager performs the Run Target recovery action if a component recovery action
    is not configured or has failed, if a component fails during a Run Target transition, or if a Run Target
    transition exceeds its timeout. Verifies that it escalates to the fallback Run Target if the Run Target recovery
    action fails.

    The Run Targets used have a Run Target recovery action that differs from the fallback Run Target:
      - rt_switch_action: contains a component whose recovery action only switches to the fallback Run Target,
        which is killed.
      - rt_unconfigured: contains a component without any recovery_action in the configuration, which is killed.
      - rt_restart_exhausted: contains a component with a restart recovery action, which is killed, and
        whose single restart attempt fails.
      - rt_gated_switch: the transition is kept in progress by a gated component. A component with a restart recovery
        action, which is already active, is killed during the transition.
      - rt_activation_timeout: the transition_timeout_ms of 1000 ms elapses while a gated component, whose
        ready_timeout_ms is 30 s, never reports running.
      - rt_failing_recovery: its component is killed, so the recovery switches to rt_broken_recovery. The activation
        of rt_broken_recovery fails, because the binary of its component does not exist. The recovery action
        of rt_broken_recovery (rt_recovery) must not be run for this failed recovery transition.


    Negative cases, in which no Run Target recovery action must be performed:
      - rt_restart_succeeds: a component with a restart recovery action is killed outside of a transition and
        restarts successfully. Only the component is restarted and the Run Target stays active.
      - rt_within_timeout: the transition completes within its transition_timeout_ms.
      - After the recovery to rt_recovery, the fallback Run Target is not activated.

    Expected Behaviour: In the other cases rt_recovery is activated with the source kRecoveryAction and becomes the
    active Run Target; the fallback Run Target is not activated.
    For rt_failing_recovery, the fallback Run Target is activated with the source kRecoveryAction.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/config.bin")],
        cwd=str(remote_test_dir),
    )

    assert_test_results(
        {"control_client_test_driver.xml", "crashing_restart_succeeds.xml"}
    )
