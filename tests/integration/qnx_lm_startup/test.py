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

# Written by the fd_check components of the image: the fds each of them inherited, one per line.
# The concurrent ones start in parallel with the State Manager, the late one after it.
FD_CHECK_FILES = [f"/tmp/fd_check_concurrent_{n}" for n in range(4)] + [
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


def open_fds(target, process_name):
    exit_code, output = run(target, f"pidin -P {process_name} fds")
    assert exit_code == 0, f"pidin failed: {output}"
    return output


def uses_fsevmgr(fds):
    return "fsnotify" in fds or "fsevmgr" in fds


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
def test_launch_manager_does_not_use_fsevmgr(target):
    """
    Objective: Verifies that offering the control service does not make the Launch Manager use inotify, so that the
    Launch Manager does not depend on fsevmgr. The State Manager, which searches for the service and therefore uses
    inotify, shows that such a use would be visible.

    Expected Behaviour: Once the State Manager reached the Launch Manager, the State Manager has an fd of fsevmgr
    open and the Launch Manager has none.
    """
    content = wait_for_file_content(
        target, ACTIVE_RUN_TARGET_FILE, lambda text: text.strip() == "Running"
    )
    assert content is not None, f"{ACTIVE_RUN_TARGET_FILE} was never written"

    state_manager_fds = open_fds(target, "state_manager")
    assert uses_fsevmgr(state_manager_fds), (
        f"The State Manager is expected to use fsevmgr:\n{state_manager_fds}"
    )
    launch_manager_fds = open_fds(target, "launch_manager")
    assert not uses_fsevmgr(launch_manager_fds), (
        f"The Launch Manager uses fsevmgr:\n{launch_manager_fds}"
    )


@add_test_properties(
    partially_verifies=[],
    test_type="interface-test",
    derivation_technique="error-guessing",
)
@pytest.mark.parametrize("result_file", FD_CHECK_FILES)
def test_no_fd_is_inherited(target, result_file):
    """
    Objective: Verifies that no process inherits an fd of the Launch Manager, in particular none of mw::com. The
    Launch Manager creates mw::com objects while other processes are started, so this relies on mw::com opening
    every fd with FD_CLOEXEC.

    The concurrent instances start in parallel with the State Manager, so they only catch a leak if a process is
    spawned while the control service is created. The late instance starts after the control service was offered
    and checks that the fds opened by it are not inheritable.

    Expected Behaviour: Every instance of fd_check reports an empty list of inherited fds.
    """
    content = wait_for_file_content(target, result_file, lambda text: True)
    assert content is not None, f"{result_file} was never written"
    inherited = content.splitlines()
    assert not inherited, f"The process inherited the fds {', '.join(inherited)}"
