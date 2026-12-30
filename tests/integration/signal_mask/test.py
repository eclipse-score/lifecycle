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
from tests.utils.testing_utils.target_utils import file_exists
from tests.utils.testing_utils.test_results import assert_test_results
from attribute_plugin import add_test_properties


@add_test_properties(
    partially_verifies=[
        "comp_req__launch_man__launcher_exit_shutdown",
    ],
    test_type="interface-test",
    derivation_technique="explorative-testing",
)
def test_signal_mask(target, setup_test, assert_test_results, remote_test_dir):
    """
    Objective: Verifies the signal masks of the Launch Manager and of the processes it launches.

    The Launch Manager blocks all signals except the fault signals in all of its threads and receives SIGTERM and SIGINT
    on its signal handler thread. A launched process checks its own mask and the masks of the Launch Manager threads,
    then the test ends with SIGTERM.
    Expected Behaviour:
    - The launched process has no blocked signals.
    - On Linux, every thread of the Launch Manager blocks the signals it does not handle, every thread except the
      signal handler thread blocks SIGTERM and SIGINT, and the main thread does not block the fault signals.
    - The Launch Manager keeps running when it receives a signal it does not handle.
    - The Launch Manager shuts down on SIGTERM and stops the launched process with SIGTERM.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/config.bin")],
        cwd=str(remote_test_dir),
    )

    assert_test_results({"signal_mask_process.xml"})
    assert file_exists(target, remote_test_dir / "sigterm_received"), (
        "The launched process was not stopped with SIGTERM"
    )
