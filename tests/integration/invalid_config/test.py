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
from attribute_plugin import add_test_properties

EXIT_FAILURE = 1


@add_test_properties(
    fully_verifies=[
        "comp_req__launch_man__comp_dep_ver_run_time",
    ],
    partially_verifies=["feat_req__lifecycle__config_file_verification"],
    test_type="requirements-based",
    derivation_technique="error-guessing",
)
def test_invalid_config(target, setup_test, remote_test_dir):
    """
    Objective: Verifies that the Launch Manager exits with an error result when
    it is given an invalid configuration at startup.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/invalid_config.bin")],
        cwd=str(remote_test_dir),
        expected_exit_code=EXIT_FAILURE,
    )
