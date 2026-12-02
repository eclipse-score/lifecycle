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
"""The fake watchdog (fake_watchdog.c) runs inside the Launch Manager and logs each call; the tests read that log."""

import logging
from dataclasses import dataclass
from pathlib import Path
from typing import List, Tuple

import pytest
from attribute_plugin import add_test_properties

from tests.utils.testing_utils.setup_test import setup_test  # noqa: F401 (autouse fixture)
from tests.utils.testing_utils.target_utils import remove_file, send_signal, wait_until

logger = logging.getLogger(__name__)


@dataclass
class WatchdogLog:
    """Events of the fake watchdog log as (monotonic ms, event)."""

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
    # `watchdog.max_timeout_ms` in config.json.
    WATCHDOG_TIMEOUT_MS = 5000

    def __init__(self, target, remote_directory: Path):
        self._target = target
        self._remote_directory = remote_directory
        self._log = remote_directory / "fake_watchdog.log"
        self._process = None
        self.pid = None

    def start(self):
        remove_file(self._target, self._log)
        # FAKE_WATCHDOG_DEVICE must equal `watchdog.device_file_path` in config.json.
        environment = (
            f"LD_PRELOAD={self._remote_directory / 'libfake_watchdog.so'} "
            f"FAKE_WATCHDOG_DEVICE={self._remote_directory / 'fake_watchdog'} "
            f"FAKE_WATCHDOG_LOG={self._log}"
        )
        # The targets run this through a shell, so the variables apply to the Launch Manager only.
        self._process = self._target.execute_async(
            f"{environment} {self._remote_directory / 'launch_manager'}",
            args=["-c", str(self._remote_directory / "etc/config.bin")],
            cwd=str(self._remote_directory),
        )
        wait_until(
            lambda: len(self.read_log().keepalives()) > 0,
            timeout_s=10.0,
            message="The Launch Manager did not notify the fake watchdog",
        )
        self.pid = int(self.read_log().values("open")[0].removeprefix("pid="))

    def stop(self):
        if self._process is None:
            return
        if self.pid is not None and self._process.is_running():
            send_signal(self._target, self.pid, "CONT")
            send_signal(self._target, self.pid, "TERM")
        exit_code = self._process.wait(timeout_s=15.0)
        assert exit_code == 0, f"The Launch Manager exited with {exit_code}"

    def count_keepalives_while_stopped(self, duration_s: int) -> Tuple[int, int]:
        # One shell command on the target, so `duration_s` is target time.
        # A stall of the target then pauses the sleep too.
        count = f"grep -c keepalive {self._log}"
        exit_code, output = self._target.execute(
            f"kill -STOP {self.pid} && before=$({count}); sleep {duration_s}; "
            f"after=$({count}); kill -CONT {self.pid}; echo $before $after"
        )
        text = output.decode() if isinstance(output, bytes) else str(output)
        assert exit_code == 0, f"Couldn't stop the Launch Manager {self.pid}: {text}"
        before, after = text.split()[-2:]
        return int(before), int(after)

    def read_log(self) -> WatchdogLog:
        exit_code, output = self._target.execute(f"cat {self._log}")
        if exit_code != 0:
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
    launch_manager = LaunchManagerWithFakeWatchdog(target, remote_test_dir)
    try:
        launch_manager.start()
        yield launch_manager
    finally:
        launch_manager.stop()


@add_test_properties(
    partially_verifies=["feat_req__lifecycle__lm_self_health_check"],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_launch_manager_notifies_watchdog_cyclically(launch_manager):
    """
    Objective: Verifies that the Launch Manager sets up the external watchdog and notifies it often enough.

    Test steps:
    1. Start the Launch Manager with a watchdog timeout in its configuration.
    2. Wait until its notifications span more than one timeout.

    Expected Behaviour: The Launch Manager sets the configured timeout and enables the watchdog.
    No gap between two notifications reaches the timeout.
    """
    # Longer than WATCHDOG_TIMEOUT_MS.
    observation_ms = 6000

    wait_until(
        lambda: _keepalive_span_ms(launch_manager.read_log()) >= observation_ms,
        timeout_s=20.0,
        message=f"The notifications of the Launch Manager did not cover {observation_ms} ms",
    )

    log = launch_manager.read_log()
    logger.info("Fake watchdog: %s", log.summary())
    assert log.values("settimeout_ms") == [str(launch_manager.WATCHDOG_TIMEOUT_MS)], (
        f"The Launch Manager did not set the watchdog timeout to {launch_manager.WATCHDOG_TIMEOUT_MS} ms: "
        f"{log.values('settimeout_ms')}"
    )
    assert log.values("setoptions") == ["0x2"], (
        f"The Launch Manager did not enable the watchdog once: {log.values('setoptions')}"
    )
    assert log.largest_keepalive_gap_ms() < launch_manager.WATCHDOG_TIMEOUT_MS, (
        f"The Launch Manager did not notify the watchdog for {log.largest_keepalive_gap_ms()} ms, "
        f"not within the timeout of {launch_manager.WATCHDOG_TIMEOUT_MS} ms"
    )


@add_test_properties(
    partially_verifies=["feat_req__lifecycle__lm_self_health_check"],
    test_type="fault-injection",
    derivation_technique="requirements-analysis",
)
def test_stopped_launch_manager_stops_watchdog_notifications(launch_manager):
    """
    Objective: Verifies that the running Launch Manager itself notifies the watchdog, so the watchdog expires when it stops.

    Test steps:
    1. Start the Launch Manager with a watchdog timeout in its configuration.
    2. Stop it with SIGSTOP for longer than the timeout, then continue it with SIGCONT.
    3. Wait until the notifications resume.

    Expected Behaviour: No notification arrives while the Launch Manager is stopped.
    The gap between two notifications is longer than the timeout.
    """
    # Longer than WATCHDOG_TIMEOUT_MS, in whole seconds for `sleep` on the target.
    count_when_stopped, count_before_continue = (
        launch_manager.count_keepalives_while_stopped(duration_s=6)
    )
    assert count_before_continue == count_when_stopped, (
        f"The watchdog was notified {count_before_continue - count_when_stopped} times while "
        "the Launch Manager was stopped"
    )

    wait_until(
        lambda: len(launch_manager.read_log().keepalives()) > count_when_stopped,
        timeout_s=10.0,
        message="The Launch Manager did not notify the watchdog again after SIGCONT",
    )

    log = launch_manager.read_log()
    logger.info("Fake watchdog: %s", log.summary())
    gap_ms = log.largest_keepalive_gap_ms()
    assert gap_ms > launch_manager.WATCHDOG_TIMEOUT_MS, (
        f"The largest gap between notifications was {gap_ms} ms, not longer than the "
        f"timeout of {launch_manager.WATCHDOG_TIMEOUT_MS} ms"
    )


def _keepalive_span_ms(log: WatchdogLog) -> int:
    times = log.keepalives()
    return times[-1] - times[0] if times else 0
