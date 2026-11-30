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
"""pytest plugin for the Health Monitor feature integration tests.

One Launch Manager runs for the whole test session. Every test activates the
Run Target of its scenario through the control daemon (`lmcontrol`). After each
test, the `hm_app` fixture brings the Launch Manager back to the `Startup` Run
Target and waits until the applications of that test have ended.

`py_itf_plugin` in BUILD loads this plugin once for all test modules, together
with `--keep-target`, so that the ITF target lives as long as the session.
"""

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

# The two independent Health Monitor implementations under test: the native C++
# implementation (`hm_app.cpp`) and the Rust implementation (`hm_app.rs`).
LANGUAGES = ["cpp", "rust"]

# Requirement partially verified by every test whose result depends on the
# checkpoint (heartbeat) supervision of the Health Monitor.
CHECKPOINT_REQUIREMENT = "feat_req__lifecycle__hm_checkpoint"

# Requirement partially verified by every test whose result depends on the
# deadline supervision of the Health Monitor.
DEADLINE_REQUIREMENT = "feat_req__lifecycle__hm_deadline"

# Requirement partially verified by every test whose result depends on the
# logical supervision of the Health Monitor.
LOGICAL_REQUIREMENT = "feat_req__lifecycle__hm_logical"

# Requirements partially verified by every test whose result depends on the alive
# supervision and the recovery action of the Launch Manager, for applications in both
# languages.
LIVELINESS_AND_RECOVERY_REQUIREMENTS = [
    "feat_req__lifecycle__liveliness_detection",
    "feat_req__lifecycle__recovery_action_support",
    "feat_req__lifecycle__prog_lang",
]

# Tests in which a correctly reporting application must not be flagged and no
# recovery action must be executed.
CORRECT_REPORTING_REQUIREMENTS = LIVELINESS_AND_RECOVERY_REQUIREMENTS

# Tests in which the application stops as a whole, so that the Launch Manager detects
# the loss of Liveliness without a detection by the Health Monitor. Without
# monitor_processes: a stopped process cannot end gracefully, so these tests cannot
# tell a kill on the alive supervision failure from a later kill.
LIVELINESS_LOSS_REQUIREMENTS = LIVELINESS_AND_RECOVERY_REQUIREMENTS

# Tests in which a supervision failure detected by the Health Monitor leads to the
# recovery action of the Launch Manager and to the application being killed, not
# terminated gracefully.
SUPERVISION_FAILURE_REQUIREMENTS = [
    *LIVELINESS_AND_RECOVERY_REQUIREMENTS,
    "feat_req__lifecycle__monitor_processes",
]

_LM_CONFIG = "etc/config.bin"
_STARTUP_RUN_TARGET = "Startup"
# Contains `verification_process test_end`, which terminates the Launch Manager.
_TEST_END_RUN_TARGET = "TestEnd"
# Created by `verification_process fallback_run_target` in the fallback Run Target.
_FALLBACK_FILE = "fallback_reached"

_LM_START_TIMEOUT_S = 10.0
_LM_STOP_TIMEOUT_S = 15.0
_APP_START_TIMEOUT_S = 5.0
_APP_STOP_TIMEOUT_S = 5.0
# The scenarios tolerate a stall of the whole target of about 1 s: the ranges in
# `hm_app.cpp` and `hm_app.rs`, and the alive supervision in `config.json`
# (reporting cycle 200 ms, failed_cycles_tolerance 6: about 1.4 s without alive
# notification). A detection therefore takes up to about 3.2 s: the Health Monitor
# maximum of 1.5 s plus the Launch Manager alive timeout of up to 1.6 s.
# Covers 30 heartbeat periods and Launch Manager alive cycles; a false detection in
# the first ~2.8 s (window minus the detection time of up to ~3.2 s) shows up within
# the window.
_NO_RECOVERY_WINDOW_S = 6.0
# Detection of up to about 3.2 s and the Run Target switch, plus a 1 s stall and margin.
_RECOVERY_TIMEOUT_S = 8.0


class LaunchManagerSession:
    """The Launch Manager running for the whole test session."""

    def __init__(self, target, remote_dir: Path):
        self.target = target
        self.remote_dir = remote_dir
        self._process = None

    @property
    def fallback_file(self) -> Path:
        return self.remote_dir / _FALLBACK_FILE

    def start(self):
        remove_file(self.target, self.fallback_file)
        self._process = self.target.execute_async(
            str(self.remote_dir / "launch_manager"),
            args=["-c", str(self.remote_dir / _LM_CONFIG)],
            cwd=str(self.remote_dir),
        )
        # The control daemon accepts requests once the Startup Run Target is active.
        wait_until(
            lambda: self._request_run_target(_STARTUP_RUN_TARGET),
            _LM_START_TIMEOUT_S,
            "Launch Manager did not activate the Startup Run Target",
            interval_s=0.2,
        )

    def stop(self):
        if not self.is_running():
            pytest.fail("Launch Manager ended before the end of the session")
        self.activate_run_target(_TEST_END_RUN_TARGET)
        exit_code = self._process.wait(_LM_STOP_TIMEOUT_S)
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
        res, output = self.target.execute(f"{self.remote_dir / 'lmcontrol'} {name}")
        if res != 0:
            logger.info("lmcontrol %s failed: %s", name, output)
        return res == 0


class HmApp:
    """A Health Monitor test application running one scenario.

    In `config.json` the component is called `hm_<lang>_<scenario>` and its
    Run Target `rt_hm_<lang>_<scenario>`. The application writes its PID to
    `<component>.pid` once it has started the Health Monitor and reported
    Running, and to `<component>.exited` when it ends gracefully on SIGTERM or
    SIGINT. A killed application leaves no `<component>.exited`.

    Creating the handle removes these files of an earlier test.
    """

    def __init__(self, session: LaunchManagerSession, lang: str, scenario: str):
        self._session = session
        self.name = f"hm_{lang}_{scenario}"
        self.run_target = f"rt_{self.name}"
        self._pid_file = session.remote_dir / f"{self.name}.pid"
        self._exited_file = session.remote_dir / f"{self.name}.exited"
        self._pid: Optional[int] = None
        remove_file(session.target, self._pid_file)
        remove_file(session.target, self._exited_file)

    def start(self):
        """Activate the Run Target of the scenario and wait until the application runs."""
        self._session.activate_run_target(self.run_target)
        wait_until(self.has_started, _APP_START_TIMEOUT_S, f"{self.name} did not start")

    def has_started(self) -> bool:
        """Return whether the application has written its PID file, and remember the PID."""
        self._pid = read_pid(self._session.target, self._pid_file)
        return self._pid is not None

    def is_running(self) -> bool:
        return self._pid is not None and is_pid_alive(self._session.target, self._pid)

    def inject_fault(self):
        """Make the application violate its supervision once, see `--fault` of the application."""
        send_signal(self._session.target, self._pid, "USR1")

    def suspend(self):
        """Stop the whole application with SIGSTOP: neither it nor its Health Monitor runs any more."""
        send_signal(self._session.target, self._pid, "STOP")

    def assert_no_recovery(self):
        """Assert that the application keeps running and no recovery action happens."""
        assert_stays_false(
            self._session.fallback_reached,
            _NO_RECOVERY_WINDOW_S,
            f"Fallback Run Target was activated while {self.name} reported correctly",
        )
        assert self.is_running(), f"{self.name} ended while it reported correctly"

    def assert_recovery(self):
        """Assert that the fallback Run Target is activated and the application was killed.

        A graceful termination, as done by a Run Target switch, is not accepted.
        """
        wait_until(
            self._session.fallback_reached,
            _RECOVERY_TIMEOUT_S,
            f"Fallback Run Target was not activated after the fault of {self.name}",
        )
        self._assert_killed()

    def assert_recovery_to(self, recovery_app: "HmApp"):
        """Assert that the configured recovery action switched to the Run Target of `recovery_app`.

        That Run Target is activated and stays active, the fallback Run Target is not
        activated, and the application was killed.
        """
        session = self._session
        wait_until(
            lambda: recovery_app.has_started() or session.fallback_reached(),
            _RECOVERY_TIMEOUT_S,
            f"No recovery action was executed after the fault of {self.name}",
        )
        assert not session.fallback_reached(), (
            f"Fallback Run Target was activated instead of {recovery_app.run_target}, "
            f"the recovery action configured for {self.name}"
        )
        self._assert_killed()
        assert_stays_false(
            session.fallback_reached,
            _NO_RECOVERY_WINDOW_S,
            f"Fallback Run Target was activated after {recovery_app.run_target}, "
            f"the recovery action configured for {self.name}",
        )
        assert recovery_app.is_running(), (
            f"{recovery_app.name} ended in {recovery_app.run_target}, "
            f"the recovery action configured for {self.name}"
        )

    def _assert_killed(self):
        """Assert that the application ends without its graceful termination."""
        wait_until(
            lambda: not self.is_running(),
            _APP_STOP_TIMEOUT_S,
            f"{self.name} still runs after the recovery action",
        )
        assert not file_exists(self._session.target, self._exited_file), (
            f"{self.name} was terminated gracefully, not killed by the Launch Manager "
            "after its supervision failure"
        )


@pytest.fixture(scope="session")
def launch_manager(request, target):
    """Deploy the test binaries once and run one Launch Manager for the whole session."""
    deploy_test_binaries(request.config, target)
    session = LaunchManagerSession(
        target, Path(request.config.getoption("--score-test-remote-directory"))
    )
    session.start()
    yield session
    session.stop()


@pytest.fixture(autouse=True)
def isolate_test(launch_manager):
    """Start every test with a running Launch Manager and without an earlier fallback marker."""
    assert launch_manager.is_running(), "Launch Manager ended in an earlier test"
    launch_manager.remove_fallback_marker()


@pytest.fixture
def hm_app(launch_manager) -> Iterator:
    """Factory for the test application of a scenario: `hm_app(lang, scenario)`.

    After the test, the Launch Manager returns to the Startup Run Target and the
    fixture waits until the applications of the test have ended, so that an
    application that does not stop is reported against this test.
    """
    apps: List[HmApp] = []

    def _create(lang: str, scenario: str) -> HmApp:
        app = HmApp(launch_manager, lang, scenario)
        apps.append(app)
        return app

    yield _create

    launch_manager.activate_run_target(_STARTUP_RUN_TARGET)
    for app in apps:
        wait_until(
            lambda app=app: not app.is_running(),
            _APP_STOP_TIMEOUT_S,
            f"{app.name} still runs after activating {_STARTUP_RUN_TARGET}",
        )
