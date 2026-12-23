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
from tests.utils.testing_utils.test_results import (
    assert_test_results,
    get_testcase_property,
)
from attribute_plugin import add_test_properties


def find_logs(logs, pattern):
    """Returns (index, match) of every log message matching the pattern."""
    return [
        (index, match)
        for index, log in enumerate(logs)
        if (match := pattern.search(log.message))
    ]


def assert_activated_and_stopped(logs, component):
    """
    Asserts that the component has one activation log and one log of its
    termination after being stopped, both for the same pid.
    Returns the indices of the two logs.
    """
    starts = find_logs(
        logs,
        re.compile(
            rf"Component:\s*{component}\s*pid:\s*(\d+)\s*is ready, activation took\s*\d+\s*ms"
        ),
    )
    stops = find_logs(
        logs,
        re.compile(
            rf"Component:\s*{component}\s*pid:\s*(\d+)\s*terminated after being stopped \(expected\)"
        ),
    )
    assert len(starts) == 1, (
        f"Expected one activation log for {component}, got {len(starts)}"
    )
    assert len(stops) == 1, (
        f"Expected one deactivation log for {component}, got {len(stops)}"
    )
    assert starts[0][1].group(1) == stops[0][1].group(1), (
        f"Activation and deactivation logs of {component} report different pids "
        f"({starts[0][1].group(1)} and {stops[0][1].group(1)})"
    )
    return starts[0][0], stops[0][0]


@add_test_properties(
    fully_verifies=["comp_req__launch_man__process_log"],
    partially_verifies=["feat_req__lifecycle__logging_support"],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_component_activation_log(
    target, setup_test, assert_test_results, remote_test_dir, test_output_dir
):
    """
    Objective: Verifies that the launch manager logs all component activations
    and deactivations.

    The initial Run Target starts component_logging, which exits successfully
    on its own, and component_deactivated_by_switch. The control client then
    switches to switch_target, which stops component_deactivated_by_switch and
    starts component_activated_by_switch. component_activated_by_switch is
    stopped when the launch manager shuts down.
    Expected Behaviour: The launch manager's DLT log contains an activation and
    a termination entry for each component, with the pid of the component.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/config.bin")],
        cwd=str(remote_test_dir),
    )

    # Also downloads the launch manager's LM.dlt to test_output_dir.
    assert_test_results(
        {
            "control_client_test_driver.xml",
            "logging_process.xml",
            "reporting_process_component_deactivated_by_switch.xml",
            "reporting_process_component_activated_by_switch.xml",
        }
    )

    pid = get_testcase_property(test_output_dir / "logging_process.xml", "pid")
    logs = parse_dlt_file(test_output_dir / "LM.dlt")

    start_pattern = re.compile(
        r"Component:\s*component_logging\s*pid:\s*(\d+)\s*is ready, activation took\s*\d+\s*ms"
    )
    termination_pattern = re.compile(
        r"Component:\s*component_logging\s*pid:\s*(\d+)\s*terminated\s.*\(expected\)"
    )

    starts = [match for log in logs if (match := start_pattern.search(log.message))]
    assert len(starts) == 1, (
        f"Expected one activation log for component_logging, got {len(starts)} "
        f"in {len(logs)} log messages"
    )
    assert starts[0].group(1) == pid, (
        f"Activation log reports the wrong pid (got: {starts[0].group(1)}, expected: {pid})"
    )

    terminations = [
        match for log in logs if (match := termination_pattern.search(log.message))
    ]
    assert len(terminations) == 1, (
        f"Expected one termination log, got {len(terminations)} "
        f"in {len(logs)} log messages"
    )
    assert terminations[0].group(1) == pid, (
        f"Termination log reports the wrong pid (got: {terminations[0].group(1)}, expected: {pid})"
    )

    switches = find_logs(
        logs,
        re.compile(
            r"Completed the request for Run Target\s*switch_target\s*in\s*\d+\s*ms"
        ),
    )
    assert len(switches) == 1, (
        f"Expected one completed switch to switch_target, got {len(switches)}"
    )
    switch_index = switches[0][0]

    _, deactivated_stop = assert_activated_and_stopped(
        logs, "component_deactivated_by_switch"
    )
    assert deactivated_stop < switch_index, (
        "component_deactivated_by_switch was not stopped by the switch to switch_target"
    )

    activated_start, activated_stop = assert_activated_and_stopped(
        logs, "component_activated_by_switch"
    )
    assert activated_start < switch_index < activated_stop, (
        "component_activated_by_switch was not started by the switch to switch_target, "
        "or was stopped before the shutdown"
    )

    assert_activated_and_stopped(logs, "control_client_test_driver")
