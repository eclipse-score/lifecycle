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
def test_alive_overflow_before_activation(
    target, setup_test, assert_test_results, remote_test_dir
):
    """
    Objective: Verifies that a checkpoint ring buffer overflow before the alive supervision is
    activated neither fails the supervision nor leaves the component unsupervised.

    Every start of the component overflowing overflows its checkpoint ring buffer before it reports
    running. The first start then reports normally for 2s and stops reporting.

    Expected Behaviour:
      - The overflow does not fail the supervision: the first start is the one that stops reporting.
      - The first start is supervised: it is killed and restarted when it stops reporting.
      - Startup stays the active Run Target, the fallback Run Target is not activated.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/config.bin")],
        cwd=str(remote_test_dir),
        timeout=30,
    )

    assert_test_results({"control_client_test_driver.xml"})
