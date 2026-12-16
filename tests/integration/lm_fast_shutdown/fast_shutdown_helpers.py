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
"""Runs a fast shutdown test and checks the processes the Launch Manager leaves running.

After a fast shutdown, the processes started by the Launch Manager keep running. They are in their own process
groups, so the test setup does not stop them. They record their PIDs, so they are checked and killed through
those PID files.
"""

from collections.abc import Iterable
from pathlib import Path

from tests.utils.testing_utils.run_test import run_test
from tests.utils.testing_utils.target_utils import (
    file_exists,
    is_pid_alive,
    read_pid,
    wait_until,
)

# Created by the control client once its test result is written.
CONTROL_CLIENT_DONE = "control_client_done"


def _recorded_pids(target, remote_test_dir: Path) -> list[int]:
    exit_code, output = target.execute(f"ls {remote_test_dir}/*.pid")
    if exit_code != 0:
        return []
    text = output.decode() if isinstance(output, bytes) else str(output)
    pids = []
    for pid_file in text.split():
        pid = read_pid(target, pid_file)
        if pid is not None:
            pids.append(pid)
    return pids


def _kill_recorded_processes(target, remote_test_dir: Path):
    for pid in _recorded_pids(target, remote_test_dir):
        target.execute(f"kill -KILL {pid}")


def run_fast_shutdown_test(
    target,
    remote_test_dir: Path,
    *,
    survivors: Iterable[str],
    stopping: Iterable[str] = (),
    never_started: Iterable[str] = (),
    called_client_library: Iterable[str] = (),
):
    """Runs the Launch Manager until it exits after the fast shutdown and checks the processes it left behind.

    @param survivors Components that must still run, without having received SIGTERM.
    @param stopping Components that the Launch Manager was stopping when the fast shutdown was requested. They
                    received SIGTERM before, but ignore it, and must still run, without having received SIGKILL.
    @param never_started Components that must never have been started.
    @param called_client_library Components that must have called their client library after the Launch Manager
                                 exited.
    """
    try:
        run_test(
            target=target,
            binary_path=str(remote_test_dir / "launch_manager"),
            args=["-c", str(remote_test_dir / "etc/config.bin")],
            cwd=str(remote_test_dir),
        )

        # The control client keeps running after the Launch Manager exited, for its own checks.
        wait_until(
            lambda: file_exists(target, remote_test_dir / CONTROL_CLIENT_DONE),
            timeout_s=15.0,
            message="The control client did not finish its checks",
        )

        for component in survivors:
            pid = read_pid(target, remote_test_dir / f"{component}.pid")
            assert pid is not None, f"{component} did not record its PID"
            assert is_pid_alive(target, pid), (
                f"{component} did not survive the fast shutdown"
            )
            assert not file_exists(target, remote_test_dir / f"{component}_sigterm"), (
                f"{component} received SIGTERM"
            )

        for component in stopping:
            pid = read_pid(target, remote_test_dir / f"{component}.pid")
            assert pid is not None, f"{component} did not record its PID"
            assert file_exists(target, remote_test_dir / f"{component}_sigterm"), (
                f"{component} was not being stopped"
            )
            assert is_pid_alive(target, pid), (
                f"{component} was stopped forcefully by the fast shutdown"
            )

        for component in never_started:
            assert not file_exists(target, remote_test_dir / f"{component}.pid"), (
                f"{component} was started"
            )

        for component in called_client_library:
            called_file = remote_test_dir / f"{component}_client_library_called"
            wait_until(
                lambda called_file=called_file: file_exists(target, called_file),
                timeout_s=5.0,
                message=f"{component} did not call its client library after the Launch Manager exited",
            )
    finally:
        _kill_recorded_processes(target, remote_test_dir)
