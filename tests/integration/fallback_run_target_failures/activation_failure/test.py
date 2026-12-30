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
from tests.utils.testing_utils.logs import parse_dlt_file
from tests.utils.testing_utils.setup_test import setup_test
from tests.utils.testing_utils.test_results import assert_test_results
from attribute_plugin import add_test_properties


@add_test_properties(
    fully_verifies=[],
    partially_verifies=[
        "comp_req__launch_man__ra_fallback_failed_esc",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_fallback_activation_failure(
    target, setup_test, assert_test_results, remote_test_dir, test_output_dir
):
    """
    Objective: Verifies that the Launch Manager stops servicing the watchdog (aborts via
    onCriticalError) when a component fails to activate during the fallback Run Target transition.

    The initial Run Target "Startup" depends on a component whose binary does not exist, so its
    activation fails and the Launch Manager switches to the fallback Run Target. The fallback Run
    Target also depends on a component with a missing binary, so its activation fails too. As there
    is no further recovery possible, the Launch Manager reports a kFallbackRunTarget critical error
    and aborts.

    Expected Behaviour:
      - The Launch Manager does not exit cleanly: onCriticalError() calls std::abort(), so the
        process is terminated by SIGABRT.
      - Its DLT log contains a FATAL message reporting the FallbackRunTarget critical error.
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

    # No component ever reaches the running state, so no XML report is produced.
    assert_test_results(set())

    # Confirm the reset was caused specifically by a failed activation during the fallback Run Target
    # transition, not by any other abort: the escalation logs a FATAL naming that exact reason
    # immediately before std::abort().
    logs = parse_dlt_file(test_output_dir / "LM.dlt")
    fatal_activation_failure = [
        log
        for log in logs
        if log.level == "fatal"
        and "failed to activate during" in log.message
        and "fallback_run_target" in log.message
    ]
    assert fatal_activation_failure, (
        "Expected a FATAL log reporting a failed activation during the fallback_run_target "
        f"transition, found none in {len(logs)} log messages"
    )
