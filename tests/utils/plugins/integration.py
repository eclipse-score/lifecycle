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
import logging
import os
import re
from pathlib import Path

import pytest

# Before any test module imports them, so that pytest explains failed asserts in these helpers.
pytest.register_assert_rewrite(
    "tests.utils.testing_utils.setup_test",
    "tests.utils.testing_utils.target_utils",
)
from tests.utils.testing_utils.test_results import check_secpol_results, download_secpol_results

logger = logging.getLogger(__name__)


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
    parser.addoption(
        "--secpolgenerate",
        action="store_true",
        default=False,
        help="""Check the security policy. Needs the secpolgenerate image
        (the default x86_64-qnx qemu_image).""",
    )
    parser.addoption(
        "--score-system",
        action="store",
        default="linux",
        choices=["linux", "qnx"],
        help="System the test target runs. Selects how test binaries are started "
        "(setpriv on linux, on on qnx). Set by the integration_test bazel macro.",
    )
    parser.addoption(
        "--score-expected-secpol",
        action="store",
        default=None,
        help="Security policy source the launch manager is expected to be covered by. With "
        "--secpolgenerate, assert_test_results fails if the generated launch manager "
        "policy uses rules this policy does not allow.",
    )
    parser.addoption(
        "--launch-manager-type",
        action="store",
        default=None,
        help="QNX security type to start the Launch Manager as (via `on -T`) and to check with "
        "--secpolgenerate. Only used with --score-system=qnx. Set by the integration_test bazel "
        "macro from SCORE_SECPOL_TYPE in tests/utils/bazel/constants.bzl. Defaults to score_lifecycle_t.",
    )
    parser.addoption(
        "--score-test-uid",
        action="store",
        default=None,
        help="Uid/gid of the unprivileged user the tests start the Launch Manager as. "
        "Set by the integration_test bazel macro from SCORE_TEST_UID in tests/utils/bazel/constants.bzl.",
    )


def _launch_manager_type(config) -> str:
    """The QNX security type the Launch Manager runs as."""
    return config.getoption("--launch-manager-type") or "score_lifecycle_t"


@pytest.fixture
def remote_test_dir(request) -> Path:
    """Returns the remote directory path for the current test."""
    return Path(request.config.getoption("--score-test-remote-directory"))


@pytest.fixture
def test_output_dir() -> Path:
    """Returns the Bazel-provided directory for undeclared test outputs."""
    return Path(os.environ["TEST_UNDECLARED_OUTPUTS_DIR"])


# Succeeds once no launch manager process is left on the target (waits up to 15 seconds).
LAUNCH_MANAGER_GONE_COMMAND = (
    "i=0; while pidin -F '%n' | grep -q launch_manager; do "
    "i=$((i+1)); [ $i -gt 15 ] && exit 1; sleep 1; done; exit 0"
)


@pytest.fixture(autouse=True)
def secpolgenerate_output(request):
    """Collects the generated security policy when --secpolgenerate is set and fails the test
    if the launch manager used something the expected policy does not allow, or if
    secpolgenerate reported errors or unused rules (see check_secpol_results)."""
    if not request.config.getoption("--secpolgenerate"):
        yield
        return

    # secpolgenerate is started by the image at boot (init.build). The target is requested
    # here so it is still alive when this fixture is torn down.
    target = request.getfixturevalue("target")
    if target.execute("test -e /dev/secpolgenerate")[0] != 0:
        logger.info("secpolgenerate is not running on this image, skipping the security policy check")
        yield
        return
    yield

    # Only read the policy once the launch manager (and so everything it started) is gone,
    # otherwise rules used late in the test could be missing and the check would be flaky.
    exit_code, output = target.execute(LAUNCH_MANAGER_GONE_COMMAND)
    assert exit_code == 0, (
        f"The launch manager is still running at the end of the test, the generated "
        f"security policy would be incomplete: {output}"
    )

    type_name = _launch_manager_type(request.config)
    out_dir = (
        Path(os.environ["TEST_UNDECLARED_OUTPUTS_DIR"])
        / "secpolgenerate"
        / re.sub(r"[^A-Za-z0-9_.-]+", "_", request.node.nodeid)
    )
    results = download_secpol_results(target, out_dir, type_name)
    logger.info("secpolgenerate output written to %s", out_dir)

    expected_secpol = request.config.getoption("--score-expected-secpol")
    assert expected_secpol, "--secpolgenerate requires --score-expected-secpol"
    assert check_secpol_results(Path(expected_secpol), results), (
        f"The security policy check failed, see the log and {out_dir}. "
        f"Expected policy: {expected_secpol}"
    )


def pytest_configure(config):
    binary_path = config.getoption("--score-test-binary-path", default=None)
    if binary_path is not None:
        os.environ["SCORE_TEST_BINARY_PATH"] = binary_path

    remote_dir = config.getoption("--score-test-remote-directory", default=None)
    if remote_dir is not None:
        os.environ["SCORE_TEST_REMOTE_DIRECTORY"] = remote_dir

    system = config.getoption("--score-system", default=None)
    if system is not None:
        os.environ["SCORE_TEST_SYSTEM"] = system
    if system == "qnx":
        os.environ["SCORE_LAUNCH_MANAGER_TYPE"] = _launch_manager_type(config)

    test_uid = config.getoption("--score-test-uid", default=None)
    if test_uid is not None:
        os.environ["SCORE_TEST_UID"] = test_uid

    test_runner = config.getoption("--test_runner", default=None)
    if test_runner is not None:
        os.environ["SCORE_TEST_RUNNER"] = test_runner
