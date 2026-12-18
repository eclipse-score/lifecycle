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
from pathlib import Path

from tests.utils.testing_utils.setup_test import setup_test
from tests.utils.testing_utils.run_test import run_test
from tests.utils.testing_utils.test_results import assert_test_results
from attribute_plugin import add_test_properties

# Written by the fd_check components, see config.json: the fds each of them inherited, one per line.
CONCURRENT_RESULTS = [
    f"/tmp/tests/fd_inheritance/fd_check_concurrent_{n}" for n in range(4)
]
LATE_RESULT = "/tmp/tests/fd_inheritance/fd_check_late"


@add_test_properties(
    fully_verifies=[],
    partially_verifies=[],
    test_type="interface-test",
    derivation_technique="error-guessing",
)
def test_fd_inheritance(target, setup_test, assert_test_results, remote_test_dir):
    """
    Objective: Verifies that the processes started by the Launch Manager do not inherit its fds, in particular none
    of mw::com, which the Launch Manager creates right before it starts the State Manager. This relies on mw::com
    opening every fd with FD_CLOEXEC.

    The concurrent fd_check components start in parallel with the State Manager, so they only catch a leak if a
    process is spawned while the control service is created. The late fd_check component starts after the State
    Manager, which is after the control service was offered, and catches fds which stay inheritable.

    Expected Behaviour: Every fd_check component reports that it inherited no fd.
    """
    target.execute(f"rm -f {' '.join(CONCURRENT_RESULTS)} {LATE_RESULT}")

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/config.bin")],
        cwd=str(remote_test_dir),
    )

    assert_test_results({"control_client_test_driver.xml"})

    leaks = {}
    for result_file in CONCURRENT_RESULTS + [LATE_RESULT]:
        exit_code, output = target.execute(f"cat {result_file}")
        assert exit_code == 0, f"{result_file} was not written"
        inherited = output.decode(errors="replace").splitlines()
        if inherited:
            leaks[Path(result_file).name] = inherited

    assert not leaks, f"Processes inherited fds from the Launch Manager: {leaks}"
