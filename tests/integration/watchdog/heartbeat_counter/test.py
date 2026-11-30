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
        "comp_req__launch_man__lm_ext_watchdog_notify",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_watchdog_heartbeat_counter(
    target, setup_test, assert_test_results, remote_test_dir
):
    """
    Objective: Verifies that the heartbeat of the default watchdog increases while
    the Launch Manager is running and stops increasing while the Launch Manager
    does not execute.

    The heartbeat_monitor component opens the heartbeat shared memory region as
    described in the integration documentation and observes the counter. It
    freezes the Launch Manager with SIGSTOP and resumes it with SIGCONT.

    Expected Behaviour: The heartbeat increases while the Launch Manager is
    running, keeps its value while the Launch Manager is frozen and increases
    again after the Launch Manager is resumed.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/config.bin")],
        cwd=str(remote_test_dir),
    )

    assert_test_results({"heartbeat_monitor.xml"})
