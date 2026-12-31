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
import time

from tests.utils.testing_utils.logs import parse_dlt_file
from tests.utils.testing_utils.setup_test import setup_test
from tests.utils.testing_utils.test_results import assert_test_results
from attribute_plugin import add_test_properties


@add_test_properties(
    fully_verifies=[],
    partially_verifies=[
        "comp_req__launch_man__failure_detect",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_fallback_component_crash(
    target, setup_test, assert_test_results, remote_test_dir, test_output_dir
):
    """
    Objective: Verifies that the Launch Manager stops servicing the watchdog (aborts via
    onCriticalError) when a component of the active fallback Run Target terminates unexpectedly.

    A control client reports running, requests the fallback Run Target, and waits for the fallback
    activation callback - which confirms the fallback Run Target is active. It then kills the fallback
    component (by the pid the component published). The crash of a component of the active fallback Run
    Target cannot be recovered, so the Launch Manager reports a kFallbackRunTarget critical error and
    aborts. The control client observes the Launch Manager's termination before writing its report.

    Expected Behaviour:
      - The Launch Manager does not exit cleanly: onCriticalError() calls std::abort(), so the
        process is terminated by SIGABRT.
      - The control client's report passes (fallback became active, then the Launch Manager aborted).
      - The Launch Manager's DLT log contains a FATAL message reporting that a component terminated
        unexpectedly during the fallback Run Target.
    """

    process = target.execute_async(
        str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/config.bin")],
        cwd=str(remote_test_dir),
    )
    exit_code = process.wait(15)

    # onCriticalError() calls std::abort(), so the Launch Manager is terminated by SIGABRT and does
    # not shut down cleanly. This is the primary, deterministic signal that the watchdog reset fired.
    assert exit_code != 0, (
        "Expected the Launch Manager to abort (watchdog reset), "
        f"but it exited cleanly with {exit_code}"
    )

    # The control client confirms the Launch Manager aborted before it writes its report, so its XML
    # appears shortly after the Launch Manager exits. Wait for it before asserting the results.
    control_client_xml = f"{remote_test_dir}/control_client_test_driver.xml"
    for _ in range(100):
        rc, _ = target.execute(f"test -e {control_client_xml}")
        if rc == 0:
            break
        time.sleep(0.1)

    # The control client's report must be present and passing; also downloads LM.dlt.
    assert_test_results({"control_client_test_driver.xml"})

    # Confirm the reset was caused specifically by a component terminating unexpectedly during the
    # fallback Run Target, not by any other abort: the escalation logs a FATAL naming that exact
    # reason immediately before std::abort().
    logs = parse_dlt_file(test_output_dir / "LM.dlt")
    fatal_crash = [
        log
        for log in logs
        if log.level == "fatal"
        and "terminated unexpectedly during" in log.message
        and "fallback_run_target" in log.message
    ]
    assert fatal_crash, (
        "Expected a FATAL log reporting a component terminating unexpectedly during the "
        f"fallback_run_target, found none in {len(logs)} log messages"
    )
