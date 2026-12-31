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
"""Launch Manager session controlled through lmcontrol.

The config needs the Run Targets Startup (with control_daemon) and TestEnd (with test_end),
and a fallback component that creates fallback_reached.
"""

import logging
from pathlib import Path

import pytest

from tests.utils.testing_utils.target_utils import file_exists, remove_file, wait_until

logger = logging.getLogger(__name__)


class LaunchManagerSession:
    STARTUP_RUN_TARGET = "Startup"

    def __init__(self, target, remote_directory: Path):
        self.target = target
        self.remote_directory = remote_directory
        self._process = None

    @property
    def fallback_file(self) -> Path:
        # The component of the fallback Run Target creates it.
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
            pytest.fail("Launch Manager ended before it was stopped")
        # `test_end` in TestEnd ends the Launch Manager. On QEMU it cannot be signaled directly.
        self.activate_run_target("TestEnd")
        exit_code = self._process.wait(timeout_s=15.0)
        assert exit_code == 0, f"Launch Manager exited with {exit_code}"

    def is_running(self) -> bool:
        return self._process is not None and self._process.is_running()

    def activate_run_target(self, name: str):
        # Does not wait until the Run Target is active.
        assert self._request_run_target(name), f"Couldn't request Run Target {name}"

    def remove_fallback_marker(self):
        remove_file(self.target, self.fallback_file)

    def fallback_reached(self) -> bool:
        return file_exists(self.target, self.fallback_file)

    def output_length(self) -> int:
        return len(self._process.get_output())

    def output_since(self, position: int) -> str:
        return self._process.get_output()[position:]

    def _request_run_target(self, name: str) -> bool:
        exit_code, output = self.target.execute(
            f"{self.remote_directory / 'lmcontrol'} {name}"
        )
        if exit_code != 0:
            logger.info("lmcontrol %s failed: %s", name, output)
        return exit_code == 0
