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
        "feat_req__lifecycle__hm_checkpoint",
        "feat_req__lifecycle__liveliness_detection",
        "feat_req__lifecycle__recovery_action_support",
        "feat_req__lifecycle__prog_lang",
        "comp_req__health_monitor__alive_notify",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
@pytest.mark.parametrize("language", LANGUAGES)
def test_regular_heartbeats_do_not_trigger_recovery(language, hm_app):
    """
    Objective: Verifies that checkpoint supervision accepts heartbeats within the allowed range.

    Test steps:
    1. Start the application, which sends heartbeats within the range.
    2. Check that no recovery action happens while it reports correctly.

    Expected Behaviour: The application keeps running.
    The Launch Manager does not activate the fallback Run Target.
    """
    app = hm_app(language, "heartbeat_ok")
    app.start()
    app.assert_no_recovery()


@add_test_properties(
    partially_verifies=[
        "feat_req__lifecycle__hm_checkpoint",
        "feat_req__lifecycle__liveliness_detection",
        "feat_req__lifecycle__recovery_action_support",
        "feat_req__lifecycle__prog_lang",
        "feat_req__lifecycle__monitor_processes",
        "comp_req__health_monitor__hb_too_late",
        "comp_req__health_monitor__alive_notify",
        "comp_req__health_monitor__alive_withhold",
    ],
    test_type="fault-injection",
    derivation_technique="equivalence-classes",
)
@pytest.mark.parametrize("language", LANGUAGES)
def test_missing_heartbeat_triggers_recovery(language, hm_app):
    """
    Objective: Checkpoint supervision detects a missing heartbeat.

    Expected Behaviour: The Health Monitor stops sending alive notifications.
    The Launch Manager activates the fallback Run Target and kills the application.
    """
    hm_app(language, "heartbeat_missing").assert_fault_triggers_recovery()


@add_test_properties(
    partially_verifies=[
        "feat_req__lifecycle__hm_checkpoint",
        "feat_req__lifecycle__liveliness_detection",
        "feat_req__lifecycle__recovery_action_support",
        "feat_req__lifecycle__prog_lang",
        "feat_req__lifecycle__monitor_processes",
        "comp_req__health_monitor__hb_too_early",
        "comp_req__health_monitor__alive_notify",
        "comp_req__health_monitor__alive_withhold",
        "comp_req__health_monitor__failure_latch",
    ],
    test_type="fault-injection",
    derivation_technique="equivalence-classes",
)
@pytest.mark.parametrize("language", LANGUAGES)
def test_too_early_heartbeat_triggers_recovery(language, hm_app):
    """
    Objective: Checkpoint supervision detects a heartbeat that comes too early.
    After the fault, the heartbeats are correct again.

    Expected Behaviour: The Health Monitor stops sending alive notifications and does not start again.
    The Launch Manager activates the fallback Run Target and kills the application.
    """
    hm_app(language, "heartbeat_too_frequent").assert_fault_triggers_recovery()
