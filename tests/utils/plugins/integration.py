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
        help="""The target runs a secpolgenerate image. After each test, copy the
        generated policy (and the unused/errors reports) from
        /dev/secpolgenerate on the target to the test's undeclared outputs.
        The Launch Manager is started as the security type given by
        --secpolgenerate-type and its rules are also written to a separate file.""",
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
        help="QNX security type to start the Launch Manager as (via `on -T`). "
        "Only used with --score-system=qnx. Defaults to score_lifecycle_t.",
    )
    parser.addoption(
        "--secpolgenerate-type",
        action="store",
        default="score_lifecycle_t",
        help="Security type the Launch Manager runs as when --secpolgenerate is set.",
    )


def _extract_type_rules(policy: str, type_name: str) -> str:
    """Returns the rules of `type_name` (and types derived from it) from a generated policy."""
    lines = policy.splitlines()
    out = []
    in_section = False
    for line in lines:
        if line.startswith("# === "):
            in_section = line.startswith(f"# === Rules for type {type_name}")
        if in_section:
            out.append(line)
        elif re.match(rf"(type|derive_type)\s+(\S+\s+)*{re.escape(type_name)}\b", line):
            out.append(line)
    return "\n".join(out) + "\n" if out else ""


@pytest.fixture
def remote_test_dir(request) -> Path:
    """Returns the remote directory path for the current test."""
    return Path(request.config.getoption("--score-test-remote-directory"))


@pytest.fixture
def test_output_dir() -> Path:
    """Returns the Bazel-provided directory for undeclared test outputs."""
    return Path(os.environ["TEST_UNDECLARED_OUTPUTS_DIR"])


# Starts the policy generator on the target. Same sequence as in the QNX System Security
# Guide: secpolgenerate must run, and libsecpol-gen.so must replace libsecpol.so.1, before
# the policy is pushed. Processes started afterwards (e.g. the launch manager) are observed.
SECPOLGENERATE_START_COMMANDS = [
    "on -d secpolgenerate -u -t 32",
    "waitfor /dev/secpolgenerate 5",
    "ln -P /lib/libsecpol-gen.so /proc/boot/libsecpol.so.1",
    "secpolpush",
]


@pytest.fixture(autouse=True)
def secpolgenerate_output(request):
    """Collects the generated security policy when --secpolgenerate is set."""
    if not request.config.getoption("--secpolgenerate"):
        yield
        return

    # Requested here so the target is still alive when this fixture is torn down.
    target = request.getfixturevalue("target")
    for command in SECPOLGENERATE_START_COMMANDS:
        exit_code, output = target.execute(command)
        assert exit_code == 0, f"'{command}' failed with exit code {exit_code}: {output}"
    yield

    out_dir = (
        Path(os.environ["TEST_UNDECLARED_OUTPUTS_DIR"])
        / "secpolgenerate"
        / re.sub(r"[^A-Za-z0-9_.-]+", "_", request.node.nodeid)
    )
    out_dir.mkdir(parents=True, exist_ok=True)
    for name in ("policy", "unused", "errors"):
        # secpolgenerate creates the content while it is read, so it has no
        # meaningful file size and must be read with cat (not scp).
        exit_code, output = target.execute(f"cat /dev/secpolgenerate/{name}")
        if exit_code != 0:
            logger.warning("Could not read /dev/secpolgenerate/%s (exit code %s)", name, exit_code)
            continue
        (out_dir / f"{name}.txt").write_bytes(output)
        if name == "policy":
            type_name = request.config.getoption("--secpolgenerate-type")
            rules = _extract_type_rules(output.decode(errors="replace"), type_name)
            if not rules:
                logger.warning("No rules for type %s in the generated policy", type_name)
            (out_dir / f"policy_{type_name}.txt").write_text(rules)
    logger.info("secpolgenerate output written to %s", out_dir)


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
        lm_type = config.getoption("--launch-manager-type", default=None)
        if lm_type is None and config.getoption("--secpolgenerate", default=False):
            lm_type = config.getoption("--secpolgenerate-type")
        os.environ["SCORE_LAUNCH_MANAGER_TYPE"] = lm_type or "score_lifecycle_t"

    test_runner = config.getoption("--test_runner", default=None)
    if test_runner is not None:
        os.environ["SCORE_TEST_RUNNER"] = test_runner
