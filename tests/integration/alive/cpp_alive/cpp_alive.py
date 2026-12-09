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
    fully_verifies=[
        "comp_req__launch_man__report_liveliness",
        "comp_req__launch_man__alive_failure",
    ],
    partially_verifies=[
        "comp_req__launch_man__report_lang_support",
    ],
    test_type="requirements-based",
    derivation_technique="error-guessing",
)
def test_cpp_alive(target, setup_test, assert_test_results, remote_test_dir):
    """
    Objective: Verifies that an alive supervision failure is detected for a
    C++ application, and that correct reporting is not flagged.

    1: A C++ component reports alive 5 times and then stops reporting, while
       staying alive (too few notifications).
       Expected Behaviour: Alive supervision fails, the component is stopped
       forcefully: it neither receives SIGTERM nor reaches its cleanup code.
       This is a Component Failure, so the fallback Run Target is activated.
    2: A C++ component reports alive much more often than max_indications allows
       (too many notifications).
       Expected Behaviour: Alive supervision fails, the component is stopped
       forcefully: it neither receives SIGTERM nor reaches its cleanup code.
       This is a Component Failure, so the fallback Run Target is activated
       again.
    3: A C++ component keeps reporting alive within min/max_indications.
       Expected Behaviour: The fallback Run Target is not activated. When the
       Launch Manager shuts down, the component receives SIGTERM and runs its
       cleanup code, which shows that both are recorded when they happen.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/cpp_alive.bin")],
        cwd=str(remote_test_dir),
    )

    assert_test_results({"control_client_test_driver.xml"})

    # Each cpp_alive_process creates, in its working directory,
    # <component>_sigterm_received when it receives SIGTERM, and
    # <component>_cleanup_done when it reaches its cleanup code after its main loop.
    def marker_exists(component, marker):
        exit_code, _ = target.execute(f"test -e {remote_test_dir}/{component}_{marker}")
        return exit_code == 0

    for component in ("too_few_component", "too_many_component"):
        assert not marker_exists(component, "sigterm_received"), (
            f"{component} received SIGTERM, but an alive supervision failure "
            "shall stop it without notifying it"
        )
        assert not marker_exists(component, "cleanup_done"), (
            f"{component} ran its cleanup code, but an alive supervision failure "
            "shall stop it without allowing any cleanup"
        )

    # Control: the markers are written when the component is stopped gracefully.
    assert marker_exists("success_component", "sigterm_received"), (
        "success_component did not record the SIGTERM of the Launch Manager shutdown"
    )
    assert marker_exists("success_component", "cleanup_done"), (
        "success_component did not run its cleanup code at the Launch Manager shutdown"
    )
