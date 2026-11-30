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
"""Feature integration tests of the loss of Liveliness without a Health Monitor detection."""

import pytest
from attribute_plugin import add_test_properties

from tests.integration.health_monitor.hm_fixtures import (
    LANGUAGES,
    LIVELINESS_LOSS_REQUIREMENTS,
)


@add_test_properties(
    partially_verifies=LIVELINESS_LOSS_REQUIREMENTS,
    test_type="fault-injection",
    derivation_technique="error-guessing",
)
@pytest.mark.parametrize("lang", LANGUAGES)
def test_suspended_application_triggers_recovery(lang, hm_app):
    """
    Objective: Verifies that the Launch Manager detects the loss of Liveliness
    of a stopped application. Its Health Monitor stops too and detects nothing.

    Test steps:
    1. Start the application.
    2. Check that there is no recovery while it reports correctly.
    3. Stop the whole application with SIGSTOP.
    4. Check the recovery.

    Expected Behaviour: The Launch Manager activates the fallback Run Target.
    The application no longer runs.
    """
    app = hm_app(lang, "heartbeat_ok")
    app.start()
    app.assert_no_recovery()
    app.suspend()
    app.assert_recovery()
