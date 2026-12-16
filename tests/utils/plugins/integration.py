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
import time
from pathlib import Path

import pytest
from score.itf.plugins.core import determine_target_scope

logger = logging.getLogger(__name__)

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


KERNEL_TRACE_ENV = "SCORE_KERNEL_TRACE"
_LINUX_TRACEFS = "/sys/kernel/tracing"
_LINUX_TRACE_BUFFER_KB = 65536  # per CPU, avoids dropped events in the stress tests
_LINUX_TRACE_REMOTE_FILE = "/tmp/kernel_trace.txt"
_QNX_TRACELOGGER = "/proc/boot/tracelogger"
_QNX_TRACE_FILE = "/dev/shmem/kernel_trace.kev"
_QNX_TRACE_MAX_SECONDS = 3600
# Disable the kernel call, interrupt, thread and communication event classes (tracelogger -F 1, 2, 4, 6). They make up
# nearly all events: with 1024 processes they are over 7 million events and a trace of hundreds of MB, too much for a VM
# with 2 GB of RAM and for CI artifacts. What remains are the process and system events and the user events of
# tracePoint(). Remove entries to get thread scheduling or IPC information.
_QNX_TRACE_FILTER = "-F 1 -F 2 -F 4 -F 6"


def _log_trace_location(local_path: Path) -> None:
    """Log where to find the downloaded trace after the test.

    Inside the Bazel sandbox the file is in a temporary directory, Bazel moves it to
    `bazel-testlogs/<package>/<target>/test.outputs/` after the test. `TEST_TARGET` is `//<package>:<target>`.
    """
    package, _, name = os.environ.get("TEST_TARGET", "").lstrip("/").partition(":")
    if name:
        local_path = (
            Path("bazel-testlogs") / package / name / "test.outputs" / local_path.name
        )
    logger.info(
        f"Kernel trace written to {local_path} (relative to the workspace root)"
    )


@pytest.fixture(scope=determine_target_scope)
def docker_configuration():
    """
    If the environment variable `SCORE_KERNEL_TRACE=1` is set (`--config=bench` does this) and the host has tracefs,
    the host's tracefs is bind mounted into the container, so that the kernel trace points of the
    Launch Manager end up in the host's kernel trace.
    """
    volumes = {}
    if os.environ.get(KERNEL_TRACE_ENV) == "1" and os.path.isdir(_LINUX_TRACEFS):
        volumes[_LINUX_TRACEFS] = {"bind": _LINUX_TRACEFS, "mode": "rw"}
    return {"volumes": volumes}


@pytest.fixture(autouse=True, scope=determine_target_scope)
def qnx_kernel_trace(request):
    """Record the QNX kernel trace of a QEMU test with `tracelogger`, if `SCORE_KERNEL_TRACE=1` is set.

    The trace is copied to the "undeclared" test outputs as `kernel_trace.kev`
    (`bazel-testlogs/<test>/test.outputs/outputs.zip`), and can be decoded with `traceprinter`.
    Does nothing for the Docker and host modes, which use the mount of `docker_configuration`.
    """
    try:
        is_qemu = bool(request.config.getoption("qemu_config"))
    except ValueError:  # the QEMU plugin is not loaded
        is_qemu = False
    if os.environ.get(KERNEL_TRACE_ENV) != "1" or not is_qemu:
        # Nothing to record.
        # A fixture with `yield` must always yield exactly once, so yield
        # (run the test) and return.
        yield
        return

    target = request.getfixturevalue("target")
    exit_code, output = target.execute(
        # Redirects and `&`, otherwise the SSH command does not return as tracelogger keeps the session open
        f"{_QNX_TRACELOGGER} -w {_QNX_TRACE_FILTER} -s {_QNX_TRACE_MAX_SECONDS} -f {_QNX_TRACE_FILE} </dev/null >/dev/null 2>&1 &"
    )
    if exit_code != 0:
        logger.warning(
            f"Could not start tracelogger: {output.decode(errors='replace')}"
        )
    try:
        # `yield` hands control to pytest, which now runs the test.
        yield
    finally:
        if exit_code == 0:
            target.execute("/proc/boot/slay tracelogger")
            time.sleep(1)  # let tracelogger flush and close the file
            try:
                local_path = (
                    Path(os.environ["TEST_UNDECLARED_OUTPUTS_DIR"]) / "kernel_trace.kev"
                )
                target.download(_QNX_TRACE_FILE, str(local_path))
                _log_trace_location(local_path)
            except Exception:
                logger.warning(
                    "Could not copy the kernel trace from the target", exc_info=True
                )


@pytest.fixture(autouse=True, scope=determine_target_scope)
def linux_kernel_trace(request):
    """Record the Linux kernel trace of a Docker test, if `SCORE_KERNEL_TRACE=1` is set.

    The tracefs of the host is mounted into the container by `docker_configuration`. Before the test the trace
    is cleared and switched on, after it the trace is copied to the "undeclared" test outputs as `kernel_trace.txt`
    (`bazel-testlogs/<test>/test.outputs/`). It contains the `trace_marker` events of `tracePoint()` and the
    process exec/exit events. The trace of the host is shared, so only run one test at a time to get a clean trace.
    Does nothing for the QEMU and host modes.
    """
    try:
        is_docker = bool(request.config.getoption("docker_image"))
    except ValueError:  # the Docker plugin is not loaded
        is_docker = False
    if (
        os.environ.get(KERNEL_TRACE_ENV) != "1"
        or not is_docker
        or not os.path.isdir(_LINUX_TRACEFS)
    ):
        # Nothing to record. A fixture with `yield` must always yield exactly once.
        yield
        return

    def tracefs(command):
        return target.execute(f"cd {_LINUX_TRACEFS} && {command}")

    target = request.getfixturevalue("target")
    exit_code, old_state = tracefs("cat buffer_size_kb tracing_on")
    if exit_code != 0:
        # The container cannot use tracefs, e.g. because the daemon does not share it.
        logger.warning(
            f"Could not access {_LINUX_TRACEFS} in the container: {old_state.decode(errors='replace')}"
        )
        yield
        return
    # buffer_size_kb may read "7 (expanded: 1408)" if the buffer was never used, tracing_on is the last word
    old_words = old_state.decode().split()
    old_buffer_kb, old_tracing_on = old_words[0], old_words[-1]
    tracefs(
        f"echo 0 > tracing_on && echo {_LINUX_TRACE_BUFFER_KB} > buffer_size_kb && echo > trace"
        " && echo 1 > events/sched/sched_process_exec/enable && echo 1 > events/sched/sched_process_exit/enable"
        " && echo 1 > tracing_on"
    )
    try:
        # `yield` hands control to pytest, which now runs the test.
        yield
    finally:
        tracefs(f"echo 0 > tracing_on && cat trace > {_LINUX_TRACE_REMOTE_FILE}")
        try:
            local_path = (
                Path(os.environ["TEST_UNDECLARED_OUTPUTS_DIR"]) / "kernel_trace.txt"
            )
            target.download(_LINUX_TRACE_REMOTE_FILE, str(local_path))
            _log_trace_location(local_path)
        except Exception:
            logger.warning(
                "Could not copy the kernel trace from the target", exc_info=True
            )
        # Leave the host as it was found.
        tracefs(
            "echo 0 > events/sched/sched_process_exec/enable && echo 0 > events/sched/sched_process_exit/enable"
            f" && echo {old_buffer_kb} > buffer_size_kb && echo > trace && echo {old_tracing_on} > tracing_on"
        )
