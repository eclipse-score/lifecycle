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
from tests.utils.testing_utils.run_test import run_test
from tests.utils.testing_utils.setup_test import setup_test
from tests.utils.testing_utils.test_results import assert_test_results
from attribute_plugin import add_test_properties


@add_test_properties(
    fully_verifies=[],
    partially_verifies=[
        "feat_req__lifecycle__monitor_processes",
        "comp_req__launch_man__failure_detect",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_qnx_daemon_tracking(target, setup_test, assert_test_results, remote_test_dir):
    """
    Objective: Verifies that the Launch Manager keeps monitoring a process that detaches from it with
    procmgr_daemon() (QNX).

    procmgr_daemon() leaves an "exited" wait record for the Launch Manager while the process keeps running. The
    control client drives the scenario and checks the results.

    Expected Behaviour:
      - The daemon creates its pid file after procmgr_daemon() and its Run Target
        activation completes.
      - While it runs, no recovery is started.
      - Switching to a Run Target without the daemon stops it well within its shutdown timeout, i.e. without
        stopping it forcefully, and the Launch Manager reaps it.
      - Killing the restarted daemon starts its recovery (fallback Run Target) exactly once, and the Launch Manager
        reaps it.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/config.bin")],
        cwd=str(remote_test_dir),
        timeout=30,
    )

    assert_test_results({"control_client_test_driver.xml"})
