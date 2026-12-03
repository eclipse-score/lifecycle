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

from tests.integration.health_monitor.hm_helpers import (
    LANGUAGES,
    WrongRecoveryActionError,
)


@add_test_properties(
    partially_verifies=[
        "feat_req__lifecycle__hm_checkpoint",
        "feat_req__lifecycle__liveliness_detection",
        "feat_req__lifecycle__recovery_action_support",
        "feat_req__lifecycle__prog_lang",
        "feat_req__lifecycle__monitor_processes",
    ],
    test_type="fault-injection",
    derivation_technique="requirements-analysis",
)
@pytest.mark.xfail(
    strict=True,
    raises=WrongRecoveryActionError,
    reason="Launch Manager ignores a component recovery_action other than fallback_run_target "
    "(known limitation, score/launch_manager/docs/product_documentation/known_limitations.rst)",
)
@pytest.mark.parametrize("language", LANGUAGES)
def test_supervision_failure_switches_to_configured_run_target(language, hm_app):
    """
    Objective: Verifies that the Launch Manager executes the recovery action configured for a component.

    Test steps:
    1. Start the application, whose recovery action in config.json switches to `rt_hm_<language>_heartbeat_ok`.
    2. Check that no recovery action happens while it reports correctly.
    3. Inject the fault once: the heartbeats pause for longer than the range maximum plus the alive timeout.
    4. Wait for the switch to the configured Run Target.

    Expected Behaviour: The alive supervision of the application in the Launch Manager expires.
    The Launch Manager activates the configured Run Target.
    The application of that Run Target keeps running.
    The Launch Manager does not activate the fallback Run Target.
    The application was killed, not shut down gracefully.
    """
    app = hm_app(language, "heartbeat_missing_configured_recovery")
    recovery_app = hm_app(language, "heartbeat_ok")
    app.start()
    app.assert_no_recovery()
    app.inject_fault()
    app.assert_recovery_to(recovery_app)
