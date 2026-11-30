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
"""Feature integration tests of a configured recovery action.

In `config.json` the component `hm_<lang>_heartbeat_missing_configured_recovery`
has the component recovery action `switch_run_target` to `rt_hm_<lang>_heartbeat_ok`
(`deployment_config.recovery_action`). That Run Target contains the correctly
reporting application `hm_<lang>_heartbeat_ok`, whose PID file shows that the Run
Target was activated. The Run Target recovery action of all Run Targets is the
fallback Run Target.
"""

import pytest
from attribute_plugin import add_test_properties

from tests.integration.health_monitor.hm_fixtures import (
    CHECKPOINT_REQUIREMENT,
    LANGUAGES,
    SUPERVISION_FAILURE_REQUIREMENTS,
)


@add_test_properties(
    partially_verifies=[CHECKPOINT_REQUIREMENT, *SUPERVISION_FAILURE_REQUIREMENTS],
    test_type="fault-injection",
    derivation_technique="requirements-analysis",
)
@pytest.mark.xfail(
    strict=True,
    reason="Launch Manager ignores a component recovery_action other than fallback_run_target "
    "(known limitation, score/launch_manager/docs/product_documentation/known_limitations.rst)",
)
@pytest.mark.parametrize("lang", LANGUAGES)
def test_supervision_failure_switches_to_configured_run_target(lang, hm_app):
    """
    Objective: Verifies that the Launch Manager executes the recovery action
    configured for a component. It switches to the configured Run Target.

    Test steps:
    1. Start the application. Its recovery action switches to the Run Target
       `rt_hm_<lang>_heartbeat_ok`.
    2. Check that there is no recovery while it reports correctly.
    3. Inject the fault once: the heartbeats pause for 4 s.
    4. Check the recovery to the configured Run Target.

    Expected Behaviour: The Launch Manager activates the configured Run Target,
    and the application of that Run Target keeps running. The Launch Manager does
    not activate the fallback Run Target. The application was killed, not shut
    down gracefully.

    Strict xfail: the Launch Manager supports only fallback_run_target as a
    component recovery action (known limitation, see
    score/launch_manager/docs/product_documentation/known_limitations.rst).
    """
    app = hm_app(lang, "heartbeat_missing_configured_recovery")
    recovery_app = hm_app(lang, "heartbeat_ok")
    app.start()
    app.assert_no_recovery()
    app.inject_fault()
    app.assert_recovery_to(recovery_app)
