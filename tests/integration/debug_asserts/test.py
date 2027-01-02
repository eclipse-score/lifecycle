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
import re

from attribute_plugin import add_test_properties

from tests.utils.testing_utils.setup_test import setup_test  # noqa: F401 (autouse fixture)


@add_test_properties(
    partially_verifies=[],
    test_type="interface-test",
    derivation_technique="explorative-testing",
)
def test_debug_assert_prints_message_and_aborts(target, remote_test_dir):
    """
    Objective: Verifies that binaries built via integration_test() enable
    debug asserts and link the assertion handler.

    Expected Behaviour: debug_assert_probe aborts with a non-zero exit code
    and prints the failed condition, location, and message.
    """
    exit_code, output = target.execute(f"{remote_test_dir / 'debug_assert_probe'} 2>&1")
    text = output.decode(errors="replace") if isinstance(output, bytes) else str(output)

    assert exit_code != 0, (
        f"Expected debug_assert_probe to abort, but it exited with 0. Output: {text!r}"
    )
    assert "Assertion failed: false" in text, (
        f"Expected assertion condition in output, got: {text!r}"
    )
    assert "Location:" in text, f"Expected assertion location in output, got: {text!r}"
    assert re.search(r"Message:\s+integration_debug_assert_probe", text), (
        f"Expected assertion message in output, got: {text!r}"
    )
