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

# Must match common.hpp.
PTY_OUTPUT = "/tmp/tests/terminal/pty_output"
FILE_TERMINAL = "/tmp/tests/terminal/file_terminal"
STDOUT_MARKER = "terminal_process: hello on stdout"
STDERR_MARKER = "terminal_process: hello on stderr"


def read_remote_file(target, path):
    exit_code, output = target.execute(f"cat {path}")
    assert exit_code == 0, f"Could not read {path}"
    return output.decode(errors="replace")


@add_test_properties(
    fully_verifies=["comp_req__launch_man__terminal_support"],
    partially_verifies=["feat_req__lifecycle__sandbox_options"],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_terminal(target, setup_test, assert_test_results, remote_test_dir):
    """
    Objective: Verifies the "terminal" sandbox option with a pseudo terminal and with a regular file.

    pty_provider creates a pseudo terminal and a regular file. The Launch Manager then starts one
    terminal process with each of them as its terminal. Each process checks that it leads its own
    session and process group, that its standard file descriptors refer to the terminal, that no
    other file descriptor does, and, for the pseudo terminal, that it is the controlling terminal
    with the process in the foreground. Each process then writes a line to stdout and to stderr.

    Expected Behaviour: All checks pass, and both lines reach the pseudo terminal and the regular file.
    """

    run_test(
        target=target,
        binary_path=str(remote_test_dir / "launch_manager"),
        args=["-c", str(remote_test_dir / "etc/config.bin")],
        cwd=str(remote_test_dir),
    )

    assert_test_results(
        {
            "pty_provider.xml",
            "terminal_process_pty.xml",
            "terminal_process_file.xml",
        }
    )

    for path in (PTY_OUTPUT, FILE_TERMINAL):
        output = read_remote_file(target, path)
        assert STDOUT_MARKER in output, f"stdout did not reach {path}:\n{output}"
        assert STDERR_MARKER in output, f"stderr did not reach {path}:\n{output}"
