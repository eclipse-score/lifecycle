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
"""Helpers to observe and control processes and files on an ITF target.

The commands only use shell builtins and basic tools (test, rm, cat, kill),
so they work on the Linux Docker image as well as on QNX (ksh and toybox).
Processes are identified by PID files instead of /proc, which is not
portable between Linux and QNX.
"""

import time
from typing import Callable, Optional

# Interval between two evaluations of a predicate that `wait_until` waits for.
_POLL_INTERVAL_S = 0.1
# Interval between two evaluations of a predicate that must stay false. Each evaluation
# runs a command on the target; a condition that stays true once it occurs, such as a
# marker file, is still seen within the window.
_OBSERVE_INTERVAL_S = 0.5


def file_exists(target, path) -> bool:
    """Return whether `path` exists on the target."""
    res, _ = target.execute(f"test -e {path}")
    return res == 0


def remove_file(target, path):
    """Remove `path` on the target, ignoring a missing file."""
    res, output = target.execute(f"rm -f {path}")
    assert res == 0, f"Couldn't remove {path}: {output}"


def read_pid(target, pid_file) -> Optional[int]:
    """Return the PID stored in `pid_file`, or None if the file is missing or empty."""
    res, output = target.execute(f"cat {pid_file}")
    if res != 0:
        return None
    text = output.decode().strip() if isinstance(output, bytes) else str(output).strip()
    return int(text) if text.isdigit() else None


def is_pid_alive(target, pid: int) -> bool:
    """Return whether a process with `pid` exists on the target."""
    res, _ = target.execute(f"kill -0 {pid}")
    return res == 0


def send_signal(target, pid: int, signal: str):
    """Send `signal` (a name without the SIG prefix, e.g. "USR1") to `pid`."""
    res, output = target.execute(f"kill -{signal} {pid}")
    assert res == 0, f"Couldn't send SIG{signal} to {pid}: {output}"


def wait_until(
    predicate: Callable[[], bool],
    timeout_s: float,
    message: str,
    interval_s: float = _POLL_INTERVAL_S,
):
    """Poll `predicate` until it is true, fail with `message` after `timeout_s`."""
    deadline = time.monotonic() + timeout_s
    while not predicate():
        if time.monotonic() >= deadline:
            raise AssertionError(f"{message} (timeout {timeout_s} s)")
        time.sleep(interval_s)


def assert_stays_false(predicate: Callable[[], bool], duration_s: float, message: str):
    """Poll `predicate` for `duration_s` and fail with `message` as soon as it is true.

    `predicate` is also evaluated at the end of the window.
    """
    deadline = time.monotonic() + duration_s
    while time.monotonic() < deadline:
        assert not predicate(), message
        time.sleep(min(_OBSERVE_INTERVAL_S, max(0.0, deadline - time.monotonic())))
    assert not predicate(), message
