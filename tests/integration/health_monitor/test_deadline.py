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
    partially_verifies=[
        "feat_req__lifecycle__hm_deadline",
        "feat_req__lifecycle__liveliness_detection",
        "feat_req__lifecycle__recovery_action_support",
        "feat_req__lifecycle__prog_lang",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
@pytest.mark.parametrize("language", LANGUAGES)
def test_timely_deadlines_do_not_trigger_recovery(language, hm_app):
    """
    Objective: Verifies that deadline supervision accepts work that ends within the allowed range.

    Test steps:
    1. Start the application, which repeats a deadline around work that ends within the range.
    2. Check that no recovery action happens while it reports correctly.

    Expected Behaviour: The application keeps running.
    The Launch Manager does not activate the fallback Run Target.
    """
    app = hm_app(language, "deadline_ok")
    app.start()
    app.assert_no_recovery()


@add_test_properties(
    partially_verifies=[
        "feat_req__lifecycle__hm_deadline",
        "feat_req__lifecycle__liveliness_detection",
        "feat_req__lifecycle__recovery_action_support",
        "feat_req__lifecycle__prog_lang",
        "feat_req__lifecycle__monitor_processes",
    ],
    test_type="fault-injection",
    derivation_technique="equivalence-classes",
)
@pytest.mark.parametrize(
    "scenario",
    [
        pytest.param("deadline_too_early", id="too_early"),
        pytest.param("deadline_not_stopped", id="not_stopped"),
    ],
)
@pytest.mark.parametrize("language", LANGUAGES)
def test_deadline_violation_triggers_recovery(language, scenario, hm_app):
    """
    Objective: Verifies that deadline supervision detects work that ends too early or never ends.

    Test steps:
    1. Start the application, which repeats a deadline around work that ends within the range.
    2. Check that no recovery action happens while it reports correctly.
    3. Inject the fault once.
       `too_early`: the deadline stops right after its start.
       `not_stopped`: the deadline never stops.
    4. Wait for the recovery action.

    Expected Behaviour: The alive supervision of the application in the Launch Manager expires.
    The Launch Manager activates the fallback Run Target.
    The application was killed, not shut down gracefully.
    """
    app = hm_app(language, scenario)
    app.start()
    app.assert_no_recovery()
    app.inject_fault()
    app.assert_recovery()
