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
"""Feature integration tests of the Health Monitor logical supervision."""

import pytest
from attribute_plugin import add_test_properties

from tests.integration.health_monitor.hm_fixtures import (
    CORRECT_REPORTING_REQUIREMENTS,
    LANGUAGES,
    LOGICAL_REQUIREMENT,
    SUPERVISION_FAILURE_REQUIREMENTS,
)


@add_test_properties(
    partially_verifies=[LOGICAL_REQUIREMENT, *CORRECT_REPORTING_REQUIREMENTS],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
@pytest.mark.parametrize("lang", LANGUAGES)
def test_valid_state_sequence_does_not_trigger_recovery(lang, hm_app):
    """
    Objective: Verifies that logical supervision does not flag an application
    whose states follow the configured sequence.

    Test steps:
    1. Start the application. It moves through the states idle, working and
       reporting in this cycle, one transition every 100 ms.
    2. Check that there is no recovery while it reports correctly.

    Expected Behaviour: The application keeps running. The Launch Manager does
    not activate the fallback Run Target.
    """
    app = hm_app(lang, "logic_ok")
    app.start()
    app.assert_no_recovery()


@add_test_properties(
    partially_verifies=[LOGICAL_REQUIREMENT, *SUPERVISION_FAILURE_REQUIREMENTS],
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
@pytest.mark.parametrize("lang", LANGUAGES)
def test_logical_error_triggers_recovery(lang, scenario, hm_app):
    """
    Objective: Verifies that logical supervision detects a state reached out of
    the configured sequence or a state outside the configured graph.

    Test steps:
    1. Start the application. It moves through the states idle, working and
       reporting in this cycle, one transition every 100 ms.
    2. Check that there is no recovery while it reports correctly.
    3. Inject the fault once. `invalid_transition`: one transition skips the
       next state of the cycle. `unknown_state`: one transition goes to a state
       that is not in the graph, and no transition follows.
    4. Check the recovery.

    Expected Behaviour: The Launch Manager activates the fallback Run Target.
    The application was killed, not shut down gracefully.
    """
    app = hm_app(lang, scenario)
    app.start()
    app.assert_no_recovery()
    app.inject_fault()
    app.assert_recovery()
