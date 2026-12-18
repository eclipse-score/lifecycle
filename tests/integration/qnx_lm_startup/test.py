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
"""Startup of tests/utils/environments/x86_64-qnx-lm, where the Launch Manager is the only process started by the
startup script."""

import time

import pytest
from attribute_plugin import add_test_properties

# Daemons started by the Launch Manager. The first four are what mw::com depends on.
DAEMONS = [
    "slogger2",
    "pipe",
    "fsevmgr",
    "devb-ram",
    "devc-ser8250",
    "pci-server",
    "random",
    "io-sock",
    "sshd",
]

# Expected QNX devices
DEVICES = [
    "/dev/slog2",
    "/dev/pipe",
    "/dev/fsnotify",
    "/dev/ram0",
    "/dev/ser1",
    "/dev/pci",
    "/dev/random",
    "/dev/socket",
    "/dev/ram1",
]

# Directories that were mounted during startup and expected to be writable
WRITABLE_DIRECTORIES = ["/tmp", "/tmp_discovery"]

# Written by the State Manager of the image whenever a Run Target became active.
ACTIVE_RUN_TARGET_FILE = "/tmp/state_manager_active_run_target"

# Written by the fd_check components of the image. The concurrent ones start in parallel with the State Manager,
# the late one after the control service has been offered.
FD_CHECK_FILES = [f"/tmp/fd_check_concurrent_{index}" for index in range(1, 5)] + [
    "/tmp/fd_check_late"
]

# Time for the components to start, which is slow when QEMU has no KVM.
STARTUP_TIMEOUT_SECONDS = 30


def run(target, command):
    exit_code, output = target.execute(command)
    return exit_code, output.decode(errors="replace")


def wait_for_file_content(target, path, accept):
    """Polls `path` until it exists and `accept(content)` holds, or the timeout expires.

    Returns the last content read, or None if the file never existed.
    """
    deadline = time.monotonic() + STARTUP_TIMEOUT_SECONDS
    content = None
    while True:
        exit_code, output = run(target, f"cat {path}")
        if exit_code == 0:
            content = output
            if accept(content):
                return content
        if time.monotonic() >= deadline:
            return content
        time.sleep(0.5)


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


@add_test_properties(**TEST_PROPERTIES)
def test_state_manager_activates_run_target(target):
    """
    Objective: Verifies that the State Manager reaches the Launch Manager, although the Launch Manager creates its
    control service only right before it starts the State Manager.

    Expected Behaviour: The State Manager connects, requests the Run Target Running and is told that it is active.
    """
    content = wait_for_file_content(
        target, ACTIVE_RUN_TARGET_FILE, lambda text: text.strip() == "Running"
    )
    assert content is not None, f"{ACTIVE_RUN_TARGET_FILE} was never written"
    assert content.strip() == "Running", (
        f"The active Run Target is {content.strip()!r}, expected 'Running'"
    )


@add_test_properties(**TEST_PROPERTIES)
@pytest.mark.parametrize("path", FD_CHECK_FILES)
def test_component_inherits_no_file_descriptor(target, path):
    """
    Objective: Verifies that no component inherits a file descriptor from the Launch Manager, which now offers its
    control service while other components are already being started.

    Expected Behaviour: Every fd_check component recorded an empty list of inherited descriptors. The concurrent
    instances only catch a leak when their spawn overlaps the creation of the service, so they are probabilistic;
    the late instance deterministically covers everything mw::com opened before it started.
    """
    content = wait_for_file_content(target, path, lambda text: True)
    assert content is not None, f"{path} was never written"
    assert content.strip() == "", (
        f"Inherited file descriptors from the Launch Manager: {content.strip()}"
    )
