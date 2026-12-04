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
        "comp_req__launch_man__alive_failure",
        "comp_req__launch_man__report_liveliness",
    ],
    test_type="interface-test",
    derivation_technique="error-guessing",
)
def test_alive_overflow_from_start(
    target, setup_test, assert_test_results, remote_test_dir
):
    """
    Objective: Verifies that a component whose checkpoint ring buffer already overflowed before it
    reports running, and which keeps flooding during its activation, is never left running without
    supervision.

    Every start of the component overflowing reports alive indications without delay from process
    start; it reports running once the ring buffer overflowed, the flood never pauses.

    Expected Behaviour:
      - Preparing the supervision succeeds although the component keeps reporting.
      - Every start is killed and restarted.
      - The Launch Manager stays responsive and Startup stays the active Run Target.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/config.bin")],
        cwd=str(remote_test_dir),
        timeout=30,
    )

    assert_test_results({"control_client_test_driver.xml"})
