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

# Directories that were mounted during startup and expected to be writable
WRITABLE_DIRECTORIES = ["/tmp", "/tmp_discovery"]


def run(target, command):
    exit_code, output = target.execute(command)
    return exit_code, output.decode(errors="replace")


def running_processes(target):
    exit_code, output = run(target, "pidin arg")
    assert exit_code == 0, f"pidin failed: {output}"
    return output


TEST_PROPERTIES = dict(
    partially_verifies=[],
    test_type="interface-test",
    derivation_technique="explorative-testing",
)


@add_test_properties(**TEST_PROPERTIES)
def test_launch_manager_is_running(target):
    """
    Objective: Verifies that the Launch Manager is running.

    Expected Behaviour: launch_manager is in the process list.
    """
    assert "launch_manager" in running_processes(target)


@add_test_properties(**TEST_PROPERTIES)
@pytest.mark.parametrize("daemon", DAEMONS)
def test_daemon_is_running(target, daemon):
    """
    Objective: Verifies that the daemons of the Startup Run Target are running.

    Expected Behaviour: Every daemon is in the process list.
    """
    assert daemon in running_processes(target), f"{daemon} is not running"


@add_test_properties(**TEST_PROPERTIES)
@pytest.mark.parametrize("device", DEVICES)
def test_device_exists(target, device):
    """
    Objective: Verifies that the expected QNX devices exist.

    Expected Behaviour: Every path exists.
    """
    exit_code, output = run(target, f"ls {device}")
    assert exit_code == 0, f"{device} does not exist: {output}"


@add_test_properties(**TEST_PROPERTIES)
@pytest.mark.parametrize("directory", WRITABLE_DIRECTORIES)
def test_directory_is_writable(target, directory):
    """
    Objective: Verifies that the RAM backed directories have been created and mounted.

    Expected Behaviour: Every directory exists, is world writable and a file can be created and removed in it.
    """
    exit_code, output = run(target, f"ls -ld {directory}")
    assert exit_code == 0, f"{directory} does not exist: {output}"
    assert output.startswith("drwxrwxrwx"), (
        f"{directory} is not world writable: {output}"
    )
    exit_code, output = run(
        target, f"touch {directory}/qnx_lm_startup && rm {directory}/qnx_lm_startup"
    )
    assert exit_code == 0, f"{directory} is not writable: {output}"


@add_test_properties(
    partially_verifies=["comp_req__launch_man__terminal_support"],
    test_type="interface-test",
    derivation_technique="explorative-testing",
)
def test_console_shell_uses_serial_terminal(target):
    """
    Objective: Verifies that the console component runs the shell on the serial console
    with the "terminal" sandbox option.

    Expected Behaviour: Exactly one ksh has its standard file descriptors on /dev/ser1,
    and it leads its own session. Other ksh processes, e.g. a login shell, are ignored.
    """
    # %L is the session id
    exit_code, output = run(target, 'pidin -p ksh -F "%a %L"')
    assert exit_code == 0, f"pidin failed: {output}"
    shells = [line.split() for line in output.splitlines()[1:] if line.strip()]

    console_shells = []
    for pid, sid in shells:
        exit_code, fds_output = run(target, f"pidin -p {pid} fds")
        assert exit_code == 0, f"pidin failed: {fds_output}"
        # Each file descriptor line reads: <fd> <server pid> <flags> <offset> <path>
        paths = {
            columns[0]: columns[-1]
            for columns in (line.split() for line in fds_output.splitlines())
            if len(columns) == 5 and columns[0].isdigit()
        }
        if all(paths.get(fd) == "/dev/ser1" for fd in ("0", "1", "2")):
            console_shells.append((pid, sid))

    assert len(console_shells) == 1, (
        f"Expected one ksh with fds 0-2 on /dev/ser1, found {console_shells}: {output}"
    )
    pid, sid = console_shells[0]
    assert pid == sid, f"The console shell does not lead its own session: {output}"
