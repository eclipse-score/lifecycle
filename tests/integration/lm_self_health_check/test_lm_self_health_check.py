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
"""Feature integration tests of the self health check of the Launch Manager.

The Launch Manager runs with a fake watchdog device: `libfake_watchdog.so`, loaded
with LD_PRELOAD into the Launch Manager only, emulates the device configured in
`config.json` and logs every call to it with a monotonic timestamp in ms, see
`fake_watchdog.c`. The tests read that log.
"""

import logging
from dataclasses import dataclass
from pathlib import Path
from typing import List, Tuple

import pytest
from attribute_plugin import add_test_properties

from tests.utils.testing_utils.setup_test import setup_test  # noqa: F401 (autouse fixture)
from tests.utils.testing_utils.target_utils import remove_file, send_signal, wait_until

logger = logging.getLogger(__name__)

_REQUIREMENT = "feat_req__lifecycle__lm_self_health_check"

# `watchdog.max_timeout_ms` in config.json: an external watchdog expires if it gets no
# notification for this long. The positive test tolerates a stall of the Launch Manager
# of up to about 4.9 s.
_CONFIGURED_TIMEOUT_MS = 5000
# Same as `watchdog.device_file_path` in config.json, relative to the test directory.
_DEVICE = "fake_watchdog"
_LOG = "fake_watchdog.log"
_SHIM = "libfake_watchdog.so"

_LM_START_TIMEOUT_S = 10.0
_LM_STOP_TIMEOUT_S = 15.0
# The notifications of a healthy Launch Manager must cover more than one configured timeout.
_OBSERVATION_MS = 6000
_OBSERVATION_TIMEOUT_S = 20.0
# Longer than the configured timeout plus a margin of 1 s, measured on the target.
_STOP_S = 6
_RESUME_TIMEOUT_S = 10.0


@dataclass
class WatchdogLog:
    """Events of the fake watchdog device as (monotonic ms, event) pairs."""

    events: List[Tuple[int, str]]

    def keepalives(self) -> List[int]:
        return [time_ms for time_ms, event in self.events if event == "keepalive"]

    def values(self, name: str) -> List[str]:
        return [
            event.split(" ", 1)[1]
            for _, event in self.events
            if event.startswith(name + " ")
        ]

    def largest_keepalive_gap_ms(self) -> int:
        times = self.keepalives()
        return max(
            (later - earlier for earlier, later in zip(times, times[1:])), default=0
        )

    def summary(self) -> str:
        return (
            f"{len(self.keepalives())} keepalives, largest gap {self.largest_keepalive_gap_ms()} ms, "
            f"settimeout_ms {self.values('settimeout_ms')}, setoptions {self.values('setoptions')}"
        )


class LaunchManagerWithFakeWatchdog:
    """A Launch Manager that uses the fake watchdog device."""

    def __init__(self, target, remote_dir: Path):
        self._target = target
        self._remote_dir = remote_dir
        self._log = remote_dir / _LOG
        self._process = None
        self.pid = None

    def start(self):
        remove_file(self._target, self._log)
        environment = (
            f"LD_PRELOAD={self._remote_dir / _SHIM} "
            f"FAKE_WATCHDOG_DEVICE={self._remote_dir / _DEVICE} "
            f"FAKE_WATCHDOG_LOG={self._log}"
        )
        # Both target types run the command through a shell, so the variables are set
        # for the Launch Manager only.
        self._process = self._target.execute_async(
            f"{environment} {self._remote_dir / 'launch_manager'}",
            args=["-c", str(self._remote_dir / "etc/config.bin")],
            cwd=str(self._remote_dir),
        )
        wait_until(
            lambda: len(self.read_log().keepalives()) > 0,
            _LM_START_TIMEOUT_S,
            "The Launch Manager did not notify the fake watchdog",
        )
        self.pid = int(self.read_log().values("open")[0].removeprefix("pid="))

    def stop(self):
        """End the Launch Manager with SIGTERM and wait until it has ended."""
        if self._process is None:
            return
        if self.pid is not None and self._process.is_running():
            send_signal(self._target, self.pid, "CONT")
            send_signal(self._target, self.pid, "TERM")
        exit_code = self._process.wait(_LM_STOP_TIMEOUT_S)
        assert exit_code == 0, f"The Launch Manager exited with {exit_code}"

    def count_keepalives_while_stopped(self, duration_s: int) -> Tuple[int, int]:
        """Stop the Launch Manager for `duration_s` and count the keepalives before and after.

        One shell command on the target does it all, so `duration_s` is target time: a stall
        of the whole target stops the command together with the Launch Manager.
        """
        count = f"grep -c keepalive {self._log}"
        res, output = self._target.execute(
            f"kill -STOP {self.pid} && before=$({count}); sleep {duration_s}; "
            f"after=$({count}); kill -CONT {self.pid}; echo $before $after"
        )
        text = output.decode() if isinstance(output, bytes) else str(output)
        assert res == 0, f"Couldn't stop the Launch Manager {self.pid}: {text}"
        before, after = text.split()[-2:]
        return int(before), int(after)

    def read_log(self) -> WatchdogLog:
        res, output = self._target.execute(f"cat {self._log}")
        if res != 0:
            return WatchdogLog([])
        text = output.decode() if isinstance(output, bytes) else str(output)
        events = []
        for line in text.splitlines():
            time_ms, _, event = line.strip().partition(" ")
            if time_ms.isdigit():
                events.append((int(time_ms), event))
        return WatchdogLog(events)


@pytest.fixture
def launch_manager(target, remote_test_dir):
    """A Launch Manager with the fake watchdog, started and notifying it."""
    launch_manager = LaunchManagerWithFakeWatchdog(target, remote_test_dir)
    try:
        launch_manager.start()
        yield launch_manager
    finally:
        launch_manager.stop()


@add_test_properties(
    partially_verifies=[_REQUIREMENT],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_launch_manager_notifies_watchdog_cyclically(launch_manager):
    """
    Objective: Verifies that the Launch Manager sets up the external watchdog from
    its configuration and notifies it cyclically, often enough for the configured
    timeout.

    Test steps:
    1. Start the Launch Manager with a watchdog timeout of 5 s in its configuration.
    2. Wait until its notifications cover 6 s.

    Expected Behaviour: The Launch Manager set the watchdog timeout to 5 s and
    enabled the watchdog. The time between two notifications stayed below 5 s.
    """
    wait_until(
        lambda: _keepalive_span_ms(launch_manager.read_log()) >= _OBSERVATION_MS,
        _OBSERVATION_TIMEOUT_S,
        f"The notifications of the Launch Manager did not cover {_OBSERVATION_MS} ms",
    )

    log = launch_manager.read_log()
    logger.info("Fake watchdog: %s", log.summary())
    assert log.values("settimeout_ms") == [str(_CONFIGURED_TIMEOUT_MS)], (
        f"The Launch Manager did not set the watchdog timeout to {_CONFIGURED_TIMEOUT_MS} ms: "
        f"{log.values('settimeout_ms')}"
    )
    assert log.values("setoptions") == ["0x2"], (
        f"The Launch Manager did not enable the watchdog once: {log.values('setoptions')}"
    )
    assert log.largest_keepalive_gap_ms() < _CONFIGURED_TIMEOUT_MS, (
        f"The Launch Manager did not notify the watchdog for {log.largest_keepalive_gap_ms()} ms, "
        f"not within the timeout of {_CONFIGURED_TIMEOUT_MS} ms"
    )


@add_test_properties(
    partially_verifies=[_REQUIREMENT],
    test_type="fault-injection",
    derivation_technique="requirements-analysis",
)
def test_stopped_launch_manager_stops_watchdog_notifications(launch_manager):
    """
    Objective: Verifies that the notifications of the external watchdog come from
    the running Launch Manager itself, so the watchdog expires when it stops.

    Test steps:
    1. Start the Launch Manager with a watchdog timeout of 5 s in its configuration.
    2. Stop the Launch Manager with SIGSTOP for 6 s and continue it with SIGCONT.
    3. Wait until the notifications resume.

    Expected Behaviour: No notification arrived while the Launch Manager was
    stopped, and the gap between two notifications was longer than the timeout of
    5 s.
    """
    count_when_stopped, count_before_continue = (
        launch_manager.count_keepalives_while_stopped(_STOP_S)
    )
    assert count_before_continue == count_when_stopped, (
        f"The watchdog was notified {count_before_continue - count_when_stopped} times while "
        "the Launch Manager was stopped"
    )

    wait_until(
        lambda: len(launch_manager.read_log().keepalives()) > count_when_stopped,
        _RESUME_TIMEOUT_S,
        "The Launch Manager did not notify the watchdog again after SIGCONT",
    )

    log = launch_manager.read_log()
    logger.info("Fake watchdog: %s", log.summary())
    gap_ms = log.largest_keepalive_gap_ms()
    assert gap_ms > _CONFIGURED_TIMEOUT_MS, (
        f"The largest gap between notifications was {gap_ms} ms, not longer than the "
        f"timeout of {_CONFIGURED_TIMEOUT_MS} ms"
    )


def _keepalive_span_ms(log: WatchdogLog) -> int:
    times = log.keepalives()
    return times[-1] - times[0] if times else 0
