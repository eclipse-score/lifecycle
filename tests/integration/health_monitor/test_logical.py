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
        "feat_req__lifecycle__hm_logical",
        "feat_req__lifecycle__liveliness_detection",
        "feat_req__lifecycle__recovery_action_support",
        "feat_req__lifecycle__prog_lang",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
@pytest.mark.parametrize("language", LANGUAGES)
def test_valid_state_sequence_does_not_trigger_recovery(language, hm_app):
    """
    Objective: Verifies that logical supervision accepts transitions that the state graph allows.

    Test steps:
    1. Start the application, which cycles through the states idle, working and reporting.
    2. Check that no recovery action happens while it reports correctly.

    Expected Behaviour: The application keeps running.
    The Launch Manager does not activate the fallback Run Target.
    """
    app = hm_app(language, "logic_ok")
    app.start()
    app.assert_no_recovery()


@add_test_properties(
    partially_verifies=[
        "feat_req__lifecycle__hm_logical",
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
        pytest.param("logic_invalid_transition", id="invalid_transition"),
        pytest.param("logic_unknown_state", id="unknown_state"),
    ],
)
@pytest.mark.parametrize("language", LANGUAGES)
def test_logical_error_triggers_recovery(language, scenario, hm_app):
    """
    Objective: Verifies that logical supervision detects a transition that the graph does not allow and a state outside the graph.

    Test steps:
    1. Start the application, which cycles through the states idle, working and reporting.
    2. Check that no recovery action happens while it reports correctly.
    3. Inject the fault once.
       `invalid_transition`: one transition skips a state.
       `unknown_state`: one transition goes to a state outside the graph, and then the transitions stop.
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
