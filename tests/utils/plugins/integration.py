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
import os
from pathlib import Path

import pytest
from score.itf.plugins.core import determine_target_scope

# Before any test module imports them, so that pytest explains failed asserts in these helpers.
pytest.register_assert_rewrite(
    "tests.utils.testing_utils.setup_test",
    "tests.utils.testing_utils.target_utils",
)


def pytest_addoption(parser):
    parser.addoption(
        "--score-test-binary-path",
        action="store",
        default=None,
        help="Space-separated list of local paths to test binaries.",
    )
    parser.addoption(
        "--score-test-remote-directory",
        action="store",
        default=None,
        help="Absolute remote directory path used during test execution.",
    )
    parser.addoption(
        "--test_runner",
        action="store",
        default=None,
        help="""Wrapper program to run the test inside, for example a debugger.
        The wrapper program will be called with the test binary as its first
        argument, followed by any number of test arguments. It must execute the
        test binary with the provided arguments and exit when complete.""",
    )


@pytest.fixture
def remote_test_dir(request) -> Path:
    """Returns the remote directory path for the current test."""
    return Path(request.config.getoption("--score-test-remote-directory"))


@pytest.fixture
def test_output_dir() -> Path:
    """Returns the Bazel-provided directory for undeclared test outputs."""
    return Path(os.environ["TEST_UNDECLARED_OUTPUTS_DIR"])


def pytest_configure(config):
    binary_path = config.getoption("--score-test-binary-path", default=None)
    if binary_path is not None:
        os.environ["SCORE_TEST_BINARY_PATH"] = binary_path

    remote_dir = config.getoption("--score-test-remote-directory", default=None)
    if remote_dir is not None:
        os.environ["SCORE_TEST_REMOTE_DIRECTORY"] = remote_dir

    test_runner = config.getoption("--test_runner", default=None)
    if test_runner is not None:
        os.environ["SCORE_TEST_RUNNER"] = test_runner


_TRACEFS = "/sys/kernel/tracing"
KERNEL_TRACE_ENV = "SCORE_KERNEL_TRACE"


@pytest.fixture(scope=determine_target_scope)
def docker_configuration():
    """
    If the environment variable `SCORE_KERNEL_TRACE=1` is set (`bazel test --test_env=SCORE_KERNEL_TRACE=1`),
    the host's tracefs is bind mounted into the container, so that the kernel trace points of the
    Launch Manager end up in the host's kernel trace.
    """
    volumes = {}
    if os.environ.get(KERNEL_TRACE_ENV) == "1":
        volumes[_TRACEFS] = {"bind": _TRACEFS, "mode": "rw"}
    return {"volumes": volumes}
