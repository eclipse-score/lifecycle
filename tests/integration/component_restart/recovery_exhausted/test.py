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


@add_test_properties(
    fully_verifies=[
        "comp_req__launch_man__ra_log",
    ],
    partially_verifies=[
        "feat_req__lifecycle__monitor_processes",
        "comp_req__launch_man__failure_detect",
    ],
    test_type="interface-test",
    derivation_technique="design-analysis",
)
def test_component_restart_recovery_exhausted(
    target, setup_test, assert_test_results, remote_test_dir, test_output_dir
):
    """
    Objective: Verifies that the Launch Manager switches to the fallback Run Target when a
    component restart recovery action exceeds its retry budget, and that it logs every
    Recovery Action it executes.

    The Run Target Startup contains two components configured with the restart recovery action:
      - crashing_hanging: its restart never reports running, so its
        recovery is still in progress when the other recovery fails.
      - crashing_exhausted: activation_attempts = 2, and it fails both restart attempts, so
        its recovery fails.
    The control client kills crashing_hanging, waits until its restart has started, and then
    kills crashing_exhausted.

    Expected Behaviour:
      - Run Target "Startup" stays active while the recoveries are in progress.
      - crashing_exhausted is started exactly activation_attempts = 2 times during its
        recovery, then the Launch Manager activates the fallback Run Target.
      - The restart of crashing_hanging is stopped and not retried.
      - The Launch Manager's DLT log contains one warning for each executed Recovery Action:
        the restart of crashing_hanging, the restart of crashing_exhausted and the activation
        of the fallback Run Target.

    Neither crashing component ever restarts successfully, so only the control client writes a report.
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

    recovery_action_logs = {
        "restart of crashing_hanging": r"Component\s*crashing_hanging\s*terminated unexpectedly, starting its recovery action",
        "restart of crashing_exhausted": r"Component\s*crashing_exhausted\s*terminated unexpectedly, starting its recovery action",
        "activation of the fallback Run Target": r"Problem discovered, activating recovery state:\s*fallback_run_target",
    }
    for recovery_action, pattern in recovery_action_logs.items():
        matches = [log for log in logs if re.search(pattern, log.message)]
        assert len(matches) == 1, (
            f"Expected one log for the {recovery_action}, got {len(matches)} "
            f"in {len(logs)} log messages"
        )
        assert matches[0].level == "warn", (
            f"Expected the log for the {recovery_action} to be a warning, "
            f"got {matches[0].level}"
        )
