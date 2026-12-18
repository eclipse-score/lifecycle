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
import re

from tests.utils.testing_utils.logs import parse_dlt_file
from tests.utils.testing_utils.setup_test import setup_test
from tests.utils.testing_utils.run_test import run_test
from tests.utils.testing_utils.test_results import assert_test_results
from attribute_plugin import add_test_properties


def find_log(logs, pattern):
    """Returns the index of the only log message that matches ``pattern``."""
    matches = [
        index for index, log in enumerate(logs) if re.search(pattern, log.message)
    ]
    assert len(matches) == 1, (
        f"Expected one log matching '{pattern}', got {len(matches)} "
        f"in {len(logs)} log messages"
    )
    return matches[0]


@add_test_properties(
    fully_verifies=[],
    partially_verifies=[
        "feat_req__lifecycle__recovery_action_support",
        "comp_req__launch_man__ra_comp_failed_esc",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_component_restart_recovery_timeout(
    target, setup_test, assert_test_results, remote_test_dir, test_output_dir
):
    """
    Objective: Verifies that the Launch Manager performs the Run Target recovery action when the
    restart recovery action of a component fails because the restarted process does not report
    running within its ready timeout.

    The Run Target Startup contains crashing_timeout, configured with the restart recovery action,
    activation_attempts = 1 and ready_timeout_ms = 5000. The control client kills crashing_timeout.
    Its restart never reports running, so the restart times out.
    Currently, the Run Target recovery action is the activation of the fallback Run Target.

    Expected Behaviour:
      - Run Target "Startup" stays active while the restart is in progress.
      - crashing_timeout is restarted exactly once, then the Launch Manager activates the
        fallback Run Target as a recovery action and stops the timed out restart.
      - The Launch Manager's DLT log shows, in this order, the start of the restart, the failure
        of the restart and the activation of the fallback Run Target.

    crashing_timeout never restarts successfully, so only the control client writes a report.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=[
            "-c",
            str(remote_test_dir / "etc/config.bin"),
        ],
        cwd=str(remote_test_dir),
    )

    # Also downloads the launch manager's LM.dlt to test_output_dir.
    assert_test_results({"control_client_test_driver.xml"})

    logs = parse_dlt_file(test_output_dir / "LM.dlt")

    restart_started = find_log(
        logs,
        r"Component\s*crashing_timeout\s*terminated unexpectedly, starting its recovery action",
    )
    restart_failed = find_log(logs, r"Recovery of component.*failed")
    fallback_activated = find_log(
        logs, r"Problem discovered, activating recovery state:\s*fallback_run_target"
    )

    assert restart_started < restart_failed < fallback_activated, (
        "Expected the restart to start, then fail, then the fallback Run Target to be activated, "
        f"got log positions {restart_started}, {restart_failed}, {fallback_activated}"
    )
