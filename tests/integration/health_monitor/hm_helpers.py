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
"""Test applications of the Health Monitor feature tests."""

from typing import Optional

from tests.utils.testing_utils.launch_manager import LaunchManagerSession
from tests.utils.testing_utils.target_utils import (
    assert_stays_false,
    file_exists,
    is_pid_alive,
    read_pid,
    remove_file,
    send_signal,
    wait_until,
)

LANGUAGES = ["cpp", "rust"]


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
        self._output_position = session.output_length()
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
        self._output_position = self._session.output_length()
        send_signal(self._session.target, self._pid, "USR1")

    def suspend(self):
        self._output_position = self._session.output_length()
        send_signal(self._session.target, self._pid, "STOP")

    def assert_no_recovery(self):
        assert_stays_false(
            self._session.fallback_reached,
            self._NO_RECOVERY_WINDOW_S,
            f"Fallback Run Target was activated while {self.name} reported correctly",
        )
        assert self.is_running(), f"{self.name} ended while it reported correctly"

    def assert_fault_triggers_recovery(self):
        """Start, check that there is no recovery, inject the fault and check the recovery."""
        self.start()
        self.assert_no_recovery()
        self.inject_fault()
        self.assert_recovery()

    def assert_recovery(self):
        wait_until(
            self._session.fallback_reached,
            self._RECOVERY_TIMEOUT_S,
            f"Fallback Run Target was not activated after the fault of {self.name}",
        )
        self._assert_alive_supervision_expired()
        self._assert_killed()

    def _assert_alive_supervision_expired(self):
        # 0 notifications: an expiry caused by too many notifications does not match.
        expected = f"AliveSupervision({self.name})switchedtoEXPIRED,dueto0reportedaliveindication(s)"
        wait_until(
            lambda: expected in self._output_since_fault_without_whitespace(),
            timeout_s=2.0,
            message=f"The Launch Manager did not report that the alive supervision of {self.name} expired "
            "for missing alive notifications after the fault",
        )

    def _output_since_fault_without_whitespace(self) -> str:
        # The output arrives in chunks, which can split a line.
        return "".join(self._session.output_since(self._output_position).split())

    def _assert_killed(self):
        self.wait_until_ended(f"{self.name} still runs after the recovery action")
        # A Run Target switch also stops the application, but gracefully.
        assert not file_exists(self._session.target, self._exited_file), (
            f"{self.name} was terminated gracefully, not killed by the Launch Manager "
            "after its supervision failure"
        )
