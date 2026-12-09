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
from dataclasses import dataclass, field
from os import environ
from typing import Optional

# File touched if a test has failed.
TEST_FAILED_FILE = "test_failed"


def get_test_uid() -> int:
    """Uid/gid of the unprivileged user the Launch Manager is started as.

    Set by the integration_test bazel macro (--score-test-uid) from SCORE_TEST_UID in
    tests/utils/bazel/constants.bzl.
    """
    return int(environ["SCORE_TEST_UID"])


def _default_system() -> str:
    """System the test target runs (--score-system): "linux" or "qnx"."""
    return environ.get("SCORE_TEST_SYSTEM", "linux")


def _default_non_root_id() -> Optional[int]:
    """The Launch Manager runs as non-root on QNX. Other systems keep the current user."""
    return get_test_uid() if _default_system() == "qnx" else None


def _default_security_type() -> Optional[str]:
    """QNX security type configured for the test run (--launch-manager-type), if any."""
    return environ.get("SCORE_LAUNCH_MANAGER_TYPE") or None


@dataclass(frozen=True)
class RunAs:
    """Identity and security context to run a test binary with.

    On Linux the identity is applied with `setpriv`, on QNX with `on`.

    @param uid user Id to run as. Defaults to get_test_uid() on QNX and the current user
               on other systems. Use 0 to run as root on QNX.
    @param gid group Id to run as. Same defaults as uid.
    @param capabilities Capability names, set as inheritable and ambient. Linux only,
                        QNX uses abilities granted by the security policy instead.
    @param security_type QNX security type to run as (`on -T`). Defaults to the type
                         configured for the test run, so that the security policy in
                         quality/security/secpol.txt applies. None on non-QNX targets.
    @param system System the target runs, "linux" or "qnx". Defaults to the system
                  given by --score-system.
    """

    uid: Optional[int] = field(default_factory=_default_non_root_id)
    gid: Optional[int] = field(default_factory=_default_non_root_id)
    capabilities: Optional[list[str]] = None
    security_type: Optional[str] = field(default_factory=_default_security_type)
    system: str = field(default_factory=_default_system)

    def get_command(self, binary_path, args=None):
        """Returns (binary, args) that run the binary as this identity on the target.

        Uses `on` on QNX and `setpriv` on Linux.
        """
        if self.system == "qnx":
            return self.__get_command_qnx(binary_path, args)
        return self.__get_command_linux(binary_path, args)

    def __get_command_linux(self, binary_path, args):
        """Returns (binary, args) that run the binary as this identity using `setpriv`."""
        args = list(args or [])
        if self.uid is None and self.gid is None and not self.capabilities:
            return binary_path, args

        setpriv_args = []
        if self.uid is not None:
            setpriv_args.append(f"--reuid={self.uid}")
        if self.gid is not None:
            setpriv_args.append(f"--regid={self.gid}")
        setpriv_args.append("--clear-groups")
        caps = ",".join(f"+{cap}" for cap in self.capabilities or [])
        if caps:
            setpriv_args += [f"--inh-caps={caps}", f"--ambient-caps={caps}"]
        return "setpriv", setpriv_args + [str(binary_path)] + args

    def __get_command_qnx(self, binary_path, args):
        """Returns (binary, args) that run the binary as this identity using `on`."""
        on_args = ["-T", self.security_type] if self.security_type else []
        if self.uid is not None:
            on_args += ["-u", f"{self.uid}:{self.gid}" if self.gid is not None else str(self.uid)]
        return "on", on_args + [str(binary_path)] + list(args or [])


def run_test(
    *,
    target,
    binary_path,
    args: Optional[list[str]] = None,
    cwd="/",
    timeout=15,
    run_as: Optional[RunAs] = None,
    expect_failure=False,
    expected_exit_code: int = 0,
):
    """Run an integration test to completion.

    @param run_as Identity and security type to run the binary as. Defaults to
                  `RunAs()`, which runs as the current user with the security type
                  configured for the test run (QNX), if any.
    @param expect_failure If True, expect the fallback run target to have run
                          `fail_test` (the `test_failed` file exists), otherwise
                          expect `expected_exit_code` and no `test_failed` file.
    @param expected_exit_code Exit code the binary must end with, unless `expect_failure` is set.
                              Use it to check that the binary rejects its input, e.g. an invalid
                              configuration, by exiting with an error.

    @details `fail_test` ends the Launch Manager with SIGTERM, which shuts it down
             gracefully, so an expected failure is detected by the `test_failed`
             file and not by the exit code.
    """
    run_as = run_as if run_as is not None else RunAs()
    binary_path, local_args = run_as.get_command(binary_path, args)

    test_runner = environ.get("SCORE_TEST_RUNNER", None)
    if test_runner:
        local_args.insert(0, binary_path)
        binary_path = test_runner

    process = target.execute_async(binary_path, args=local_args, cwd=cwd)
    exit_code = process.wait(timeout)

    failed_explicitly = target.execute(f"test -e {cwd}/{TEST_FAILED_FILE}")[0] == 0

    if expect_failure:
        assert failed_explicitly, (
            f"Expected fail_test to create '{TEST_FAILED_FILE}', but it does not exist"
        )
        return

    assert exit_code == expected_exit_code, (
        f"Expected exit code {expected_exit_code}, got {exit_code}"
    )
    assert not failed_explicitly, (
        f"A component failed the test explicitly (fail_test created '{TEST_FAILED_FILE}')"
    )
