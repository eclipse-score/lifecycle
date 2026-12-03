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
from tests.utils.testing_utils.target_utils import (
    is_pid_alive,
    remove_file,
    send_signal,
    wait_until,
)

logger = logging.getLogger(__name__)


@dataclass
class WatchdogLog:
    """Events of the fake watchdog log as (monotonic ms, event)."""

    events: List[Tuple[int, str]]

    def times(self, name: str) -> List[int]:
        return [
            time_ms for time_ms, event in self.events if event.split(" ")[0] == name
        ]

    def keepalives(self) -> List[int]:
        return self.times("keepalive")

    def values(self, name: str) -> List[str]:
        return [
            event.split(" ", 1)[1]
            for _, event in self.events
            if event.startswith(name + " ")
        ]

    def output_blocked_polls(self) -> List[int]:
        """The first blocked write and the polls of the blocked thread after it."""
        return self.times("output_blocked")[:1] + self.times("output_still_blocked")

    def largest_keepalive_gap_ms(self) -> int:
        return _largest_gap_ms(self.keepalives())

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
        self._block_output_file = remote_directory / "block_output"
        self._process = None
        self.pid = None

    def start(self):
        remove_file(self._target, self._log)
        remove_file(self._target, self._block_output_file)
        # FAKE_WATCHDOG_DEVICE must equal `watchdog.device_file_path` in config.json.
        environment = (
            f"LD_PRELOAD={self._remote_directory / 'libfake_watchdog.so'} "
            f"FAKE_WATCHDOG_DEVICE={self._remote_directory / 'fake_watchdog'} "
            f"FAKE_WATCHDOG_LOG={self._log} "
            f"FAKE_WATCHDOG_BLOCK_OUTPUT={self._block_output_file}"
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
        # lmcontrol succeeds once Startup is active.
        wait_until(
            lambda: self.request_run_target("Startup"),
            timeout_s=10.0,
            message="The Launch Manager did not activate the Startup Run Target",
            interval_s=0.2,
        )

    def stop(self):
        if self._process is None:
            return
        remove_file(self._target, self._block_output_file)
        if self.pid is not None and self._process.is_running():
            send_signal(self._target, self.pid, "TERM")
        exit_code = self._process.wait(timeout_s=15.0)
        assert exit_code == 0, f"The Launch Manager exited with {exit_code}"

    def request_run_target(self, name: str) -> bool:
        exit_code, output = self._target.execute(
            f"{self._remote_directory / 'lmcontrol'} {name}"
        )
        if exit_code != 0:
            logger.info("lmcontrol %s failed: %s", name, output)
        return exit_code == 0

    def block_output(self):
        exit_code, output = self._target.execute(f"touch {self._block_output_file}")
        assert exit_code == 0, f"Couldn't create {self._block_output_file}: {output}"

    def release_output(self):
        remove_file(self._target, self._block_output_file)

    def is_running(self) -> bool:
        return is_pid_alive(self._target, self.pid)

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
        lambda: _span_ms(launch_manager.read_log().keepalives()) >= observation_ms,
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
def test_hanging_control_loop_stops_watchdog_notifications(launch_manager):
    """
    Objective: Verifies that the Launch Manager stops notifying the watchdog while its control loop hangs and its process keeps running.

    Test steps:
    1. Start the Launch Manager with a watchdog timeout in its configuration.
    2. Make every write of the main thread of the Launch Manager, which runs its control loop, to stdout or stderr block.
       Other threads that log stall too, because mw::log writes its output under one mutex.
       So a notifier independent of the control loop fails this test only if it does not log.
    3. Request another Run Target, so that the control loop logs the transition and hangs in that write.
    4. Keep the block for longer than the timeout, then release it.

    Expected Behaviour: The notifications stop for longer than the timeout before the end of the hang.
    The Launch Manager process runs during the whole time: its blocked main thread keeps polling.
    The notifications resume after the release.
    """
    # Longer than WATCHDOG_TIMEOUT_MS.
    hang_ms = 6000

    launch_manager.block_output()
    assert launch_manager.request_run_target("Running"), (
        "Couldn't request the Run Target Running"
    )
    wait_until(
        lambda: launch_manager.read_log().times("output_blocked"),
        timeout_s=5.0,
        message="The Launch Manager did not write to its output after the Run Target request",
    )
    wait_until(
        lambda: _span_ms(launch_manager.read_log().output_blocked_polls()) >= hang_ms,
        timeout_s=20.0,
        message=f"The output of the Launch Manager was not blocked for {hang_ms} ms",
    )

    log = launch_manager.read_log()
    polls = log.output_blocked_polls()
    last_notification_ms = max(t for t in log.keepalives() if t <= polls[-1])
    assert polls[-1] - last_notification_ms > launch_manager.WATCHDOG_TIMEOUT_MS, (
        f"The Launch Manager notified the watchdog {polls[-1] - last_notification_ms} ms before the end of "
        f"a {_span_ms(polls)} ms hang, within the timeout of {launch_manager.WATCHDOG_TIMEOUT_MS} ms"
    )
    # The thread polls every 100 ms; a stall of the target lasts up to about 1 s.
    assert _largest_gap_ms(polls) < 2000, (
        f"The Launch Manager process did not run for {_largest_gap_ms(polls)} ms while its output was blocked"
    )
    assert launch_manager.is_running(), (
        f"The Launch Manager {launch_manager.pid} ended while its output was blocked"
    )

    launch_manager.release_output()
    wait_until(
        lambda: any(
            time_ms > polls[-1] for time_ms in launch_manager.read_log().keepalives()
        ),
        timeout_s=10.0,
        message="The Launch Manager did not notify the watchdog again after the release",
    )
    logger.info("Fake watchdog: %s", launch_manager.read_log().summary())


def _span_ms(times: List[int]) -> int:
    return times[-1] - times[0] if times else 0


def _largest_gap_ms(times: List[int]) -> int:
    return max((later - earlier for earlier, later in zip(times, times[1:])), default=0)
