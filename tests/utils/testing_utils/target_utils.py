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
"""Helpers for files and processes on an ITF target.

The commands use only shell builtins, test, rm, cat and kill, so they run on Linux and on QNX.
/proc differs between Linux and QNX, so processes are found through PID files.
"""

import time
from typing import Callable, Optional


def file_exists(target, path) -> bool:
    exit_code, _ = target.execute(f"test -e {path}")
    return exit_code == 0


def remove_file(target, path):
    exit_code, output = target.execute(f"rm -f {path}")
    assert exit_code == 0, f"Couldn't remove {path}: {output}"


def read_pid(target, pid_file) -> Optional[int]:
    exit_code, output = target.execute(f"cat {pid_file}")
    if exit_code != 0:
        return None
    text = output.decode().strip() if isinstance(output, bytes) else str(output).strip()
    return int(text) if text.isdigit() else None


def is_pid_alive(target, pid: int) -> bool:
    exit_code, _ = target.execute(f"kill -0 {pid}")
    return exit_code == 0


def send_signal(target, pid: int, signal: str):
    exit_code, output = target.execute(f"kill -{signal} {pid}")
    assert exit_code == 0, f"Couldn't send SIG{signal} to {pid}: {output}"


def wait_until(
    predicate: Callable[[], bool],
    timeout_s: float,
    message: str,
    interval_s: float = 0.1,
):
    deadline = time.monotonic() + timeout_s
    while not predicate():
        if time.monotonic() >= deadline:
            raise AssertionError(f"{message} (timeout {timeout_s} s)")
        time.sleep(interval_s)


def assert_stays_false(predicate: Callable[[], bool], duration_s: float, message: str):
    deadline = time.monotonic() + duration_s
    while time.monotonic() < deadline:
        assert not predicate(), message
        # Coarse, because each check runs a command on the target.
        # A marker file stays once written, so the next check still sees it.
        time.sleep(min(0.5, max(0.0, deadline - time.monotonic())))
    assert not predicate(), message
