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
        "feat_req__lifecycle__recovery_action_support",
        "comp_req__launch_man__failure_detect",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_qnx_daemon_exit_status(
    target, setup_test, assert_test_results, remote_test_dir
):
    """
    Objective: Verifies which exit status the Launch Manager observes for a self-terminating process that detached
    from it with procmgr_daemon() (QNX), by whether its termination starts a recovery.

    A self-terminating component terminating with status 0 is expected, any other status starts its recovery.
    Both daemons call procmgr_daemon(EXIT_SUCCESS, ...) and then create their pid file, which is the file of their
    file_state ready condition. The control client checks that each daemon is tracked before it makes it terminate.

    Expected Behaviour:
      - A daemon exiting with EXIT_FAILURE is an expected termination and starts no recovery: for a daemon that
        exits, the Launch Manager observes the status passed to procmgr_daemon() (EXIT_SUCCESS), not its real exit
        status.
      - A daemon crashing with std::abort() starts its recovery (fallback Run Target) exactly once: for a daemon
        killed by a signal, the Launch Manager observes the signal.
      - The Launch Manager reaps both daemons.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/config.bin")],
        cwd=str(remote_test_dir),
    )

    assert_test_results({"control_client_test_driver.xml"})
