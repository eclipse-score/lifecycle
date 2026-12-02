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
"""pytest plugin of the Health Monitor feature tests."""

import logging
from pathlib import Path
from typing import Iterator, List, Optional

import pytest

from tests.utils.testing_utils.setup_test import deploy_test_binaries
from tests.utils.testing_utils.target_utils import (
    assert_stays_false,
    file_exists,
    is_pid_alive,
    read_pid,
    remove_file,
    send_signal,
    wait_until,
)

logger = logging.getLogger(__name__)

LANGUAGES = ["cpp", "rust"]


class LaunchManagerSession:
    STARTUP_RUN_TARGET = "Startup"

    def __init__(self, target, remote_directory: Path):
        self.target = target
        self.remote_directory = remote_directory
        self._process = None

    @property
    def fallback_file(self) -> Path:
        # `fallback_marker` in the fallback Run Target of config.json writes it.
        return self.remote_directory / "fallback_reached"

    def start(self):
        remove_file(self.target, self.fallback_file)
        self._process = self.target.execute_async(
            str(self.remote_directory / "launch_manager"),
            args=["-c", str(self.remote_directory / "etc/config.bin")],
            cwd=str(self.remote_directory),
        )
        # lmcontrol succeeds once Startup is active.
        wait_until(
            lambda: self._request_run_target(self.STARTUP_RUN_TARGET),
            timeout_s=10.0,
            message="Launch Manager did not activate the Startup Run Target",
            interval_s=0.2,
        )

    def stop(self):
        if not self.is_running():
            pytest.fail("Launch Manager ended before the end of the session")
        # `test_end` in TestEnd ends the Launch Manager.
        self.activate_run_target("TestEnd")
        exit_code = self._process.wait(timeout_s=15.0)
        assert exit_code == 0, f"Launch Manager exited with {exit_code}"

    def is_running(self) -> bool:
        return self._process is not None and self._process.is_running()

    def activate_run_target(self, name: str):
        assert self._request_run_target(name), f"Couldn't request Run Target {name}"

    def remove_fallback_marker(self):
        remove_file(self.target, self.fallback_file)

    def fallback_reached(self) -> bool:
        return file_exists(self.target, self.fallback_file)

    def _request_run_target(self, name: str) -> bool:
        exit_code, output = self.target.execute(
            f"{self.remote_directory / 'lmcontrol'} {name}"
        )
        if exit_code != 0:
            logger.info("lmcontrol %s failed: %s", name, output)
        return exit_code == 0


class HmApp:
    """Component `hm_<language>_<scenario>` in Run Target `rt_hm_<language>_<scenario>` of config.json."""

    # Longer than the detection time (range maximum in the scenarios plus alive supervision timeout in config.json).
    # A false detection early in the window then still shows up in it.
    _NO_RECOVERY_WINDOW_S = 6.0
    # Detection time plus the Run Target switch and a stall of the target.
    _RECOVERY_TIMEOUT_S = 8.0

    def __init__(self, session: LaunchManagerSession, language: str, scenario: str):
        self._session = session
        self.name = f"hm_{language}_{scenario}"
        self.run_target = f"rt_{self.name}"
        self._pid_file = session.remote_directory / f"{self.name}.pid"
        self._exited_file = session.remote_directory / f"{self.name}.exited"
        self._pid: Optional[int] = None
        remove_file(session.target, self._pid_file)
        remove_file(session.target, self._exited_file)

    def start(self):
        self._session.activate_run_target(self.run_target)
        wait_until(
            self.has_started, timeout_s=5.0, message=f"{self.name} did not start"
        )

    def has_started(self) -> bool:
        self._pid = read_pid(self._session.target, self._pid_file)
        return self._pid is not None

    def is_running(self) -> bool:
        return self._pid is not None and is_pid_alive(self._session.target, self._pid)

    def wait_until_ended(self, message: str):
        wait_until(lambda: not self.is_running(), timeout_s=5.0, message=message)

    def inject_fault(self):
        send_signal(self._session.target, self._pid, "USR1")

    def suspend(self):
        send_signal(self._session.target, self._pid, "STOP")

    def assert_no_recovery(self):
        assert_stays_false(
            self._session.fallback_reached,
            self._NO_RECOVERY_WINDOW_S,
            f"Fallback Run Target was activated while {self.name} reported correctly",
        )
        assert self.is_running(), f"{self.name} ended while it reported correctly"

    def assert_recovery(self):
        wait_until(
            self._session.fallback_reached,
            self._RECOVERY_TIMEOUT_S,
            f"Fallback Run Target was not activated after the fault of {self.name}",
        )
        self._assert_killed()

    def assert_recovery_to(self, recovery_app: "HmApp"):
        session = self._session
        wait_until(
            lambda: recovery_app.has_started() or session.fallback_reached(),
            self._RECOVERY_TIMEOUT_S,
            f"No recovery action was executed after the fault of {self.name}",
        )
        assert not session.fallback_reached(), (
            f"Fallback Run Target was activated instead of {recovery_app.run_target}, "
            f"the recovery action configured for {self.name}"
        )
        self._assert_killed()
        assert_stays_false(
            session.fallback_reached,
            self._NO_RECOVERY_WINDOW_S,
            f"Fallback Run Target was activated after {recovery_app.run_target}, "
            f"the recovery action configured for {self.name}",
        )
        assert recovery_app.is_running(), (
            f"{recovery_app.name} ended in {recovery_app.run_target}, "
            f"the recovery action configured for {self.name}"
        )

    def _assert_killed(self):
        self.wait_until_ended(f"{self.name} still runs after the recovery action")
        # A Run Target switch also stops the application, but gracefully.
        assert not file_exists(self._session.target, self._exited_file), (
            f"{self.name} was terminated gracefully, not killed by the Launch Manager "
            "after its supervision failure"
        )


@pytest.fixture(scope="session")
def launch_manager(request, target):
    deploy_test_binaries(request.config, target)
    session = LaunchManagerSession(
        target, Path(request.config.getoption("--score-test-remote-directory"))
    )
    session.start()
    yield session
    session.stop()


@pytest.fixture(autouse=True)
def isolate_test(launch_manager):
    assert launch_manager.is_running(), "Launch Manager ended in an earlier test"
    launch_manager.remove_fallback_marker()


@pytest.fixture
def hm_app(launch_manager) -> Iterator:
    apps: List[HmApp] = []

    def _create(language: str, scenario: str) -> HmApp:
        app = HmApp(launch_manager, language, scenario)
        apps.append(app)
        return app

    yield _create

    launch_manager.activate_run_target(launch_manager.STARTUP_RUN_TARGET)
    # An application that does not stop fails this test, not a later one.
    for app in apps:
        app.wait_until_ended(
            f"{app.name} still runs after activating {launch_manager.STARTUP_RUN_TARGET}"
        )
