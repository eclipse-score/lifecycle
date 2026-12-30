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
"""Startup of tests/utils/environments/x86_64-qnx-lm, where the Launch Manager starts the system."""

import pytest
from attribute_plugin import add_test_properties

# Daemons started by the Launch Manager.
DAEMONS = ["devc-ser8250", "pci-server", "random", "io-sock", "sshd"]

# Expected QNX devices
DEVICES = ["/dev/ser1", "/dev/pci", "/dev/random", "/dev/socket", "/dev/ram1"]


def run(target, command):
    exit_code, output = target.execute(command)
    return exit_code, output.decode(errors="replace")


def running_processes(target):
    exit_code, output = run(target, "pidin arg")
    assert exit_code == 0, f"pidin failed: {output}"
    return output


def assert_writable_directory(target, directory):
    exit_code, output = run(target, f"ls -ld {directory}")
    assert exit_code == 0, f"{directory} does not exist: {output}"
    assert output.startswith("drwxrwxrwx"), (
        f"{directory} is not world writable: {output}"
    )
    exit_code, output = run(
        target, f"touch {directory}/qnx_lm_startup && rm {directory}/qnx_lm_startup"
    )
    assert exit_code == 0, f"{directory} is not writable: {output}"


TEST_PROPERTIES = dict(
    test_type="interface-test",
    derivation_technique="explorative-testing",
)


@add_test_properties(partially_verifies=[], **TEST_PROPERTIES)
def test_launch_manager_is_running(target):
    """
    Objective: Verifies that the Launch Manager is running.

    Expected Behaviour: launch_manager is in the process list.
    """
    assert "launch_manager" in running_processes(target)


@add_test_properties(
    partially_verifies=[
        "comp_req__launch_man__start_named_run_target",
        "comp_req__launch_man__rt_comp_dep",
    ],
    **TEST_PROPERTIES,
)
@pytest.mark.parametrize("daemon", DAEMONS)
def test_daemon_is_running(target, daemon):
    """
    Objective: Verifies that the daemons of the Startup Run Target are running.

    Expected Behaviour: Every daemon is in the process list.
    """
    assert daemon in running_processes(target), f"{daemon} is not running"


@add_test_properties(
    partially_verifies=["comp_req__launch_man__start_named_run_target"],
    **TEST_PROPERTIES,
)
@pytest.mark.parametrize("device", DEVICES)
def test_device_exists(target, device):
    """
    Objective: Verifies that the expected QNX devices exist.

    Expected Behaviour: Every path exists.
    """
    exit_code, output = run(target, f"ls {device}")
    assert exit_code == 0, f"{device} does not exist: {output}"


@add_test_properties(
    partially_verifies=[
        "comp_req__launch_man__dep_based_startup_order",
        "comp_req__launch_man__conf_of_comp_ready_cond",
        "comp_req__launch_man__process_launch_args",
    ],
    **TEST_PROPERTIES,
)
def test_launch_manager_mount_is_writable(target):
    """
    Objective: The Startup Run Target mounts /tmp as a RAM disk.
    The components devb-ram, mkqnx6fs, mount and chmod start in this order.

    Expected Behaviour: /tmp exists and everyone can write to it.
    """
    assert_writable_directory(target, "/tmp")


@add_test_properties(partially_verifies=[], **TEST_PROPERTIES)
def test_startup_script_mount_is_writable(target):
    """
    Objective: The startup script mounts /tmp_discovery as a RAM disk before it starts the Launch Manager.

    Expected Behaviour: /tmp_discovery exists and everyone can write to it.
    """
    assert_writable_directory(target, "/tmp_discovery")
