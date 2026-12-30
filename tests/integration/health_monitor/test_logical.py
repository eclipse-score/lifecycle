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
        "comp_req__health_monitor__lg_initial",
        "comp_req__health_monitor__alive_notify",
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
       The first transition starts from the initial state idle.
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
        "comp_req__health_monitor__lg_invalid_trans",
        "comp_req__health_monitor__lg_initial",
        "comp_req__health_monitor__alive_notify",
        "comp_req__health_monitor__alive_withhold",
    ],
    test_type="fault-injection",
    derivation_technique="equivalence-classes",
)
@pytest.mark.parametrize("language", LANGUAGES)
def test_invalid_transition_triggers_recovery(language, hm_app):
    """
    Objective: Logical supervision detects a transition that the state graph does not allow.

    Expected Behaviour: The Health Monitor stops sending alive notifications.
    The Launch Manager activates the fallback Run Target and kills the application.
    """
    hm_app(language, "logic_invalid_transition").assert_fault_triggers_recovery()


@add_test_properties(
    partially_verifies=[
        "feat_req__lifecycle__hm_logical",
        "feat_req__lifecycle__liveliness_detection",
        "feat_req__lifecycle__recovery_action_support",
        "feat_req__lifecycle__prog_lang",
        "feat_req__lifecycle__monitor_processes",
        "comp_req__health_monitor__lg_unknown_state",
        "comp_req__health_monitor__lg_initial",
        "comp_req__health_monitor__alive_notify",
        "comp_req__health_monitor__alive_withhold",
    ],
    test_type="fault-injection",
    derivation_technique="equivalence-classes",
)
@pytest.mark.parametrize("language", LANGUAGES)
def test_transition_to_unknown_state_triggers_recovery(language, hm_app):
    """
    Objective: Logical supervision detects a transition to an unknown state.

    Expected Behaviour: The Health Monitor stops sending alive notifications.
    The Launch Manager activates the fallback Run Target and kills the application.
    """
    hm_app(language, "logic_unknown_state").assert_fault_triggers_recovery()
