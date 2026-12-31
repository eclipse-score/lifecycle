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
"""Fixtures of the Health Monitor feature tests."""

from pathlib import Path
from typing import Iterator, List

import pytest

# Before the import below, so that pytest explains failed asserts in this module too.
pytest.register_assert_rewrite("tests.integration.health_monitor.hm_helpers")

from tests.integration.health_monitor.hm_helpers import HmApp  # noqa: E402
from tests.utils.testing_utils.launch_manager import LaunchManagerSession  # noqa: E402
from tests.utils.testing_utils.setup_test import deploy_test_binaries  # noqa: E402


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
