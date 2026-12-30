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
        "comp_req__health_monitor__alive_notify",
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
        "comp_req__health_monitor__dl_too_early",
        "comp_req__health_monitor__alive_notify",
        "comp_req__health_monitor__alive_withhold",
    ],
    test_type="fault-injection",
    derivation_technique="equivalence-classes",
)
@pytest.mark.parametrize("language", LANGUAGES)
def test_deadline_stopped_too_early_triggers_recovery(language, hm_app):
    """
    Objective: Deadline supervision detects a deadline that is stopped too early.

    Expected Behaviour: The Health Monitor stops sending alive notifications.
    The Launch Manager activates the fallback Run Target and kills the application.
    """
    hm_app(language, "deadline_too_early").assert_fault_triggers_recovery()


@add_test_properties(
    partially_verifies=[
        "feat_req__lifecycle__hm_deadline",
        "feat_req__lifecycle__liveliness_detection",
        "feat_req__lifecycle__recovery_action_support",
        "feat_req__lifecycle__prog_lang",
        "feat_req__lifecycle__monitor_processes",
        "comp_req__health_monitor__dl_no_stop",
        "comp_req__health_monitor__alive_notify",
        "comp_req__health_monitor__alive_withhold",
    ],
    test_type="fault-injection",
    derivation_technique="equivalence-classes",
)
@pytest.mark.parametrize("language", LANGUAGES)
def test_deadline_not_stopped_triggers_recovery(language, hm_app):
    """
    Objective: Deadline supervision detects a deadline that is never stopped.

    Expected Behaviour: The Health Monitor stops sending alive notifications.
    The Launch Manager activates the fallback Run Target and kills the application.
    """
    hm_app(language, "deadline_not_stopped").assert_fault_triggers_recovery()
