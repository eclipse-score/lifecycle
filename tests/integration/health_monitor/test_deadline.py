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
"""Feature integration tests of the Health Monitor deadline supervision."""

import pytest
from attribute_plugin import add_test_properties

from tests.integration.health_monitor.hm_fixtures import (
    CORRECT_REPORTING_REQUIREMENTS,
    DEADLINE_REQUIREMENT,
    LANGUAGES,
    SUPERVISION_FAILURE_REQUIREMENTS,
)


@add_test_properties(
    partially_verifies=[DEADLINE_REQUIREMENT, *CORRECT_REPORTING_REQUIREMENTS],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
@pytest.mark.parametrize("lang", LANGUAGES)
def test_timely_deadlines_do_not_trigger_recovery(lang, hm_app):
    """
    Objective: Verifies that deadline supervision does not flag an application
    whose supervised work ends within the configured range.

    Test steps:
    1. Start the application. It repeats a deadline around 200 ms of work. The
       allowed range is 100 to 1500 ms.
    2. Check that there is no recovery while it reports correctly.

    Expected Behaviour: The application keeps running. The Launch Manager does
    not activate the fallback Run Target.
    """
    app = hm_app(lang, "deadline_ok")
    app.start()
    app.assert_no_recovery()


@add_test_properties(
    partially_verifies=[DEADLINE_REQUIREMENT, *SUPERVISION_FAILURE_REQUIREMENTS],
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
@pytest.mark.parametrize("lang", LANGUAGES)
def test_deadline_violation_triggers_recovery(lang, scenario, hm_app):
    """
    Objective: Verifies that deadline supervision detects work that ends too
    early or does not end within the allowed range.

    Test steps:
    1. Start the application. It repeats a deadline around 200 ms of work. The
       allowed range is 100 to 1500 ms.
    2. Check that there is no recovery while it reports correctly.
    3. Inject the fault once. `too_early`: the deadline stops right after its
       start. `not_stopped`: the deadline is never stopped.
    4. Check the recovery.

    Expected Behaviour: The Launch Manager activates the fallback Run Target.
    The application was killed, not shut down gracefully.
    """
    app = hm_app(lang, scenario)
    app.start()
    app.assert_no_recovery()
    app.inject_fault()
    app.assert_recovery()
