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
import pytest
from attribute_plugin import add_test_properties

from tests.integration.health_monitor.hm_helpers import LANGUAGES


@add_test_properties(
    # Not monitor_processes: a stopped application cannot exit gracefully, so the kill check proves nothing.
    partially_verifies=[
        "feat_req__lifecycle__liveliness_detection",
        "feat_req__lifecycle__recovery_action_support",
        "feat_req__lifecycle__prog_lang",
        "comp_req__health_monitor__alive_notify",
    ],
    test_type="fault-injection",
    derivation_technique="error-guessing",
)
@pytest.mark.parametrize("language", LANGUAGES)
def test_suspended_application_triggers_recovery(language, hm_app):
    """
    Objective: Verifies that the Launch Manager detects the loss of Liveliness of a stopped application.
    The stopped Health Monitor detects nothing.

    Test steps:
    1. Start the application.
    2. Check that no recovery action happens while it reports correctly.
    3. Stop the whole application with SIGSTOP.
    4. Wait for the recovery action.

    Expected Behaviour: The alive supervision of the application in the Launch Manager expires.
    The Launch Manager activates the fallback Run Target.
    The application no longer runs.
    """
    app = hm_app(language, "heartbeat_ok")
    app.start()
    app.assert_no_recovery()
    app.suspend()
    app.assert_recovery()
