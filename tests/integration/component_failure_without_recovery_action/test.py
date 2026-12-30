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
"""A failed component without a recovery action leads to the fallback Run Target."""

import pytest
from attribute_plugin import add_test_properties

from tests.utils.testing_utils.launch_manager import LaunchManagerSession
from tests.utils.testing_utils.setup_test import setup_test  # noqa: F401 (autouse fixture)
from tests.utils.testing_utils.target_utils import (
    assert_stays_false,
    file_exists,
    is_pid_alive,
    read_pid,
    remove_file,
    send_signal,
    wait_until,
)

RUN_TARGET = "rt_failure_without_recovery_action"
FAILING_COMPONENT = "failing_component"
OTHER_COMPONENT = "other_component"
# Created by rt_active_marker when both components are ready.
RT_ACTIVE_FILE = "rt_active"


@pytest.fixture
def launch_manager(target, remote_test_dir):
    for name in (RT_ACTIVE_FILE, f"{FAILING_COMPONENT}.pid", f"{OTHER_COMPONENT}.pid"):
        remove_file(target, remote_test_dir / name)
    launch_manager = LaunchManagerSession(target, remote_test_dir)
    launch_manager.start()
    yield launch_manager
    launch_manager.stop()


@add_test_properties(
    partially_verifies=[
        "feat_req__lifecycle__monitor_processes",
        "comp_req__launch_man__failure_detect",
        "comp_req__launch_man__ra_comp_failed_esc",
    ],
    test_type="fault-injection",
    derivation_technique="requirements-analysis",
)
def test_component_failure_without_recovery_action_activates_fallback_run_target(
    target, launch_manager
):
    """
    Objective: When a component without a recovery action is killed, the Launch Manager activates
    the fallback Run Target. config.json has no recovery_action.

    Expected Behaviour: The fallback Run Target is activated, other_component is stopped
    and failing_component is not started again.
    """
    failing_pid_file = launch_manager.remote_directory / f"{FAILING_COMPONENT}.pid"
    other_pid_file = launch_manager.remote_directory / f"{OTHER_COMPONENT}.pid"

    launch_manager.activate_run_target(RUN_TARGET)
    # ready_timeout_ms in config.json plus a margin.
    wait_until(
        lambda: file_exists(target, launch_manager.remote_directory / RT_ACTIVE_FILE),
        timeout_s=5.0,
        message=f"The Launch Manager did not start rt_active_marker of {RUN_TARGET}, "
        f"so {FAILING_COMPONENT} and {OTHER_COMPONENT} did not become ready",
    )
    # The pid files are written before the components report running.
    failing_pid = read_pid(target, failing_pid_file)
    other_pid = read_pid(target, other_pid_file)
    assert failing_pid is not None, f"No pid in {failing_pid_file}"
    assert other_pid is not None, f"No pid in {other_pid_file}"

    # The default transition_timeout_ms is 3 s.
    assert_stays_false(
        launch_manager.fallback_reached,
        duration_s=3.0,
        message=f"The fallback Run Target was activated before the failure of {FAILING_COMPONENT}",
    )
    assert is_pid_alive(target, failing_pid), (
        f"{FAILING_COMPONENT} ended before it was killed"
    )
    assert is_pid_alive(target, other_pid), f"{OTHER_COMPONENT} ended in {RUN_TARGET}"

    # A restart would write the pid file again.
    remove_file(target, failing_pid_file)
    send_signal(target, failing_pid, "KILL")

    wait_until(
        launch_manager.fallback_reached,
        timeout_s=8.0,
        message=f"The Launch Manager did not activate the fallback Run Target after the abnormal termination of "
        f"{FAILING_COMPONENT}, which has no recovery action",
    )
    # shutdown_timeout_ms in config.json plus a margin.
    wait_until(
        lambda: not is_pid_alive(target, other_pid),
        timeout_s=5.0,
        message=f"{OTHER_COMPONENT} still runs, so the Launch Manager did not leave {RUN_TARGET} "
        "for the fallback Run Target",
    )
    assert not file_exists(target, failing_pid_file), (
        f"The Launch Manager started {FAILING_COMPONENT} again after its abnormal termination, "
        "although it has no recovery action"
    )
