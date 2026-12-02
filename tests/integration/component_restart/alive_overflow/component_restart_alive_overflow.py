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
        "comp_req__launch_man__failure_detect",
    ],
    test_type="interface-test",
    derivation_technique="design-analysis",
)
def test_component_restart_alive_overflow(
    target, setup_test, assert_test_results, remote_test_dir
):
    """
    Objective: Verifies that a component restarted after an alive supervision failure caused by a
    shared memory overflow does not run without alive supervision.

    The Run Target Startup contains the component "overflowing", which is alive supervised and
    configured with the restart recovery action. On its initial start it floods its alive checkpoint
    buffer in the shared memory until it overflows. On its first restart it reports running but never
    reports alive. Later restarts report alive normally.

    Expected Behaviour:
      - The overflow fails the alive supervision; the component is stopped and restarted.
      - The restarted process is not left running without alive supervision: it is stopped and the
        component is restarted again.
      - Startup stays the active Run Target; the fallback Run Target (fail_test) is not activated.

    The checkpoint buffer currently stays in overflow after the restart, so every restart fails the
    supervision again and the component keeps being restarted. Hence only the control client writes
    a report.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=[
            "-c",
            str(remote_test_dir / "etc/component_restart_alive_overflow.bin"),
        ],
        cwd=str(remote_test_dir),
    )

    assert_test_results({"control_client_test_driver.xml"})
