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
"""The test watchdog (test_watchdog.cpp) is built into the Launch Manager and logs each call; the tests read that log."""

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

# The Launch Manager services its watchdog once per main loop iteration of self_health_check_interval_ms in config.json.
SELF_HEALTH_CHECK_INTERVAL_MS = 200
# That interval is small next to stalls of the target of about 1 s, so the bound is twice such a stall.
MAX_SERVICE_GAP_MS = 2000


@dataclass
class WatchdogLog:
    """Events of the test watchdog and of the output block as (monotonic ms, event)."""

    events: List[Tuple[int, str]]

    def names(self) -> List[str]:
        return [event.split(" ")[0] for _, event in self.events]

    def times(self, name: str) -> List[int]:
        return [
            time_ms for time_ms, event in self.events if event.split(" ")[0] == name
        ]

    def services(self) -> List[int]:
        return self.times("service")

    def output_blocked_polls(self) -> List[int]:
        """The first blocked write and the polls of the blocked thread after it."""
        return self.times("output_blocked")[:1] + self.times("output_still_blocked")

    def summary(self) -> str:
        return (
            f"init {self.times('init')}, {len(self.services())} services, "
            f"largest gap {_largest_gap_ms(self.services())} ms, deinit {self.times('deinit')}"
        )


class LaunchManagerWithTestWatchdog:
    def __init__(self, target, remote_directory: Path):
        self._target = target
        self._remote_directory = remote_directory
        self._log = remote_directory / "watchdog.log"
        self._block_output_file = remote_directory / "block_output"
        self._process = None
        self.pid = None

    def start(self):
        remove_file(self._target, self._log)
        remove_file(self._target, self._block_output_file)
        # One log for both, so that its order shows which service calls happened during the block.
        environment = (
            f"TEST_WATCHDOG_LOG={self._log} "
            f"LD_PRELOAD={self._remote_directory / 'libblock_output.so'} "
            f"BLOCK_OUTPUT_FILE={self._block_output_file} "
            f"BLOCK_OUTPUT_LOG={self._log}"
        )
        # The targets run this through a shell, so the variables apply to the Launch Manager only.
        self._process = self._target.execute_async(
            f"{environment} {self._remote_directory / 'launch_manager'}",
            args=["-c", str(self._remote_directory / "etc/config.bin")],
            cwd=str(self._remote_directory),
        )
        wait_until(
            lambda: len(self.read_log().services()) > 0,
            timeout_s=10.0,
            message="The Launch Manager did not service the test watchdog",
        )
        init_events = [
            event for _, event in self.read_log().events if event.startswith("init ")
        ]
        self.pid = int(init_events[0].removeprefix("init pid="))
        # lmcontrol succeeds once the control daemon accepts requests.
        wait_until(
            lambda: self.request_run_target("Startup"),
            timeout_s=10.0,
            message="The control daemon of the Launch Manager did not accept requests",
            interval_s=0.2,
        )

    def stop(self):
        """Ends the Launch Manager with SIGTERM; does nothing if it was already stopped."""
        if self._process is None:
            return
        process, self._process = self._process, None
        remove_file(self._target, self._block_output_file)
        if self.pid is not None and process.is_running():
            send_signal(self._target, self.pid, "TERM")
        exit_code = process.wait(timeout_s=15.0)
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
    launch_manager = LaunchManagerWithTestWatchdog(target, remote_test_dir)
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
def test_launch_manager_services_watchdog_cyclically(launch_manager):
    """
    Objective: Verifies that the Launch Manager initializes its watchdog once and services it cyclically until its orderly shutdown.

    Test steps:
    1. Start the Launch Manager built with the test watchdog.
    2. Wait until its service calls span several times the largest allowed gap.
    3. End the Launch Manager with SIGTERM.

    Expected Behaviour: The first watchdog call is the only init.
    No gap between two service calls, also during the shutdown, reaches the largest allowed gap.
    The last watchdog call is the only deinit, after the last service call.
    """
    observation_ms = 3 * MAX_SERVICE_GAP_MS

    wait_until(
        lambda: _span_ms(launch_manager.read_log().services()) >= observation_ms,
        timeout_s=20.0,
        message=f"The service calls of the Launch Manager did not cover {observation_ms} ms",
    )
    launch_manager.stop()

    log = launch_manager.read_log()
    logger.info("Test watchdog: %s", log.summary())
    names = log.names()
    assert names[0] == "init" and names.count("init") == 1, (
        f"The Launch Manager did not initialize the watchdog once before servicing it: {names[:5]}"
    )
    service_and_deinit = log.services() + log.times("deinit")
    assert _largest_gap_ms(service_and_deinit) < MAX_SERVICE_GAP_MS, (
        f"The Launch Manager did not service the watchdog for {_largest_gap_ms(service_and_deinit)} ms, "
        f"not within {MAX_SERVICE_GAP_MS} ms"
    )
    assert names[-1] == "deinit" and names.count("deinit") == 1, (
        f"The Launch Manager did not deinitialize the watchdog once after the last service call: {names[-5:]}"
    )


@add_test_properties(
    partially_verifies=["feat_req__lifecycle__lm_self_health_check"],
    test_type="fault-injection",
    derivation_technique="requirements-analysis",
)
def test_hanging_control_loop_stops_watchdog_service(launch_manager):
    """
    Objective: Verifies that the Launch Manager stops servicing its watchdog while its control loop hangs and its process keeps running.

    Test steps:
    1. Start the Launch Manager built with the test watchdog.
    2. Make every write of the main thread of the Launch Manager, which runs its control loop, to stdout or stderr block.
    3. Request another Run Target, so that the control loop logs the transition and hangs in that write.
    4. Keep the block for longer than the largest allowed gap, then release it.

    Expected Behaviour: The service calls stop for longer than the largest allowed gap before the end of the hang.
    The Launch Manager process runs during the whole time: its blocked main thread keeps polling.
    The service calls resume after the release.
    """
    hang_ms = 2 * MAX_SERVICE_GAP_MS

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
    last_service_ms = max(time_ms for time_ms in log.services() if time_ms <= polls[-1])
    assert polls[-1] - last_service_ms > MAX_SERVICE_GAP_MS, (
        f"The Launch Manager serviced the watchdog {polls[-1] - last_service_ms} ms before the end of "
        f"a {_span_ms(polls)} ms hang, within {MAX_SERVICE_GAP_MS} ms"
    )
    # The blocked thread polls every 100 ms, so its polls meet the same bound as the service calls.
    assert _largest_gap_ms(polls) < MAX_SERVICE_GAP_MS, (
        f"The Launch Manager process did not run for {_largest_gap_ms(polls)} ms while its output was blocked"
    )
    assert launch_manager.is_running(), (
        f"The Launch Manager {launch_manager.pid} ended while its output was blocked"
    )

    launch_manager.release_output()
    wait_until(
        lambda: any(
            time_ms > polls[-1] for time_ms in launch_manager.read_log().services()
        ),
        timeout_s=10.0,
        message="The Launch Manager did not service the watchdog again after the release",
    )
    logger.info("Test watchdog: %s", launch_manager.read_log().summary())


@add_test_properties(
    partially_verifies=["comp_req__launch_man__lm_ext_watchdog_cfg"],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_watchdog_service_follows_configured_interval(launch_manager):
    """
    Objective: Verifies that the Launch Manager runs its internal health check, which services the watchdog, at the configured interval.

    Test steps:
    1. Start the Launch Manager built with the test watchdog, configured with a self_health_check_interval_ms of 200 ms.
    2. Wait while the Launch Manager has no events to process, until its service calls cover ten intervals.

    Expected Behaviour: The average gap between two service calls is at least the configured interval
    and smaller than twice the configured interval.
    """
    start_ms = launch_manager.read_log().services()[-1]
    observation_ms = 10 * SELF_HEALTH_CHECK_INTERVAL_MS

    wait_until(
        lambda: launch_manager.read_log().services()[-1] - start_ms >= observation_ms,
        timeout_s=10.0,
        message=f"The service calls of the Launch Manager did not cover {observation_ms} ms",
    )

    services = launch_manager.read_log().services()
    services = services[services.index(start_ms) :]
    average_gap_ms = _span_ms(services) / (len(services) - 1)
    interval_ms = SELF_HEALTH_CHECK_INTERVAL_MS
    assert interval_ms <= average_gap_ms < 2 * interval_ms, (
        f"The Launch Manager serviced the watchdog every {average_gap_ms:.0f} ms, "
        f"not every {SELF_HEALTH_CHECK_INTERVAL_MS} ms"
    )


def _span_ms(times: List[int]) -> int:
    return times[-1] - times[0] if times else 0


def _largest_gap_ms(times: List[int]) -> int:
    return max((later - earlier for earlier, later in zip(times, times[1:])), default=0)
