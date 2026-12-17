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
from tests.utils.testing_utils.setup_test import setup_test
from tests.utils.testing_utils.run_test import run_test
from tests.utils.testing_utils.test_results import assert_test_results
from attribute_plugin import add_test_properties


@add_test_properties(
    partially_verifies=[
        "comp_req__launch_man__conf_of_comp_ready_cond",
        "feat_req__lifecycle__conditional_startup",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_ready_condition_delay(
    target, setup_test, assert_test_results, remote_test_dir
):
    """
    Objective: Verifies that a component with a delay ready condition only
    reaches its ready state once the configured delay has expired.

    The Run Target "delay" contains a native component with delay_ms 500 and a
    component depending on it. The Run Target "terminating" contains a native
    component with delay_ms 500 which exits during the delay, and a component
    depending on it.

    Expected Behaviour: The dependent component starts no earlier than 500 ms
    after the activation of the Run Target "delay" was requested. The
    activation of the Run Target "terminating" fails, the launch manager
    switches to the fallback Run Target and the dependent component is not
    started.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/config.bin")],
        cwd=str(remote_test_dir),
    )

    assert_test_results(
        {
            "control_client_test_driver.xml",
            "dependent_component.xml",
        }
    )
