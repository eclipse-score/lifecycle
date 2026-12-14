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
import time

from tests.utils.testing_utils.setup_test import setup_test
from attribute_plugin import add_test_properties

_DEMO_APPS = (
    "cpp_health_monitor_supervised_app",
    "cpp_alive_supervised_app",
    "rust_health_monitor_supervised_app",
    "cpp_lifecycle_app",
    "c_alive_supervised_app",
)

# The second instance of cpp_health_monitor_supervised_app loads its monitors from this file.
# Both instances have the same binary name, so only this argument shows the second instance.
_HMON_CONFIG_FILE = "etc/hmon_config.json"


def _assert_running(target, *binaries):
    """Assert each binary has a live entry in /proc/*/cmdline."""
    for binary in binaries:
        pattern = f"[{binary[0]}]{binary[1:]}"
        rc, _ = target.execute(f"grep -qa '{pattern}' /proc/*/cmdline 2>/dev/null")
        assert rc == 0, f"{binary} is not running"


def _assert_not_running(target, binary):
    """Assert no live /proc/*/cmdline entry exists for binary."""
    pattern = f"[{binary[0]}]{binary[1:]}"
    rc, _ = target.execute(f"grep -qa '{pattern}' /proc/*/cmdline 2>/dev/null")
    assert rc != 0, f"{binary} is still running; expected it to be stopped"


def _send_signal(target, binary, signal):
    """Find binary via /proc/*/cmdline and send signal in a single shell invocation."""
    pattern = f"[{binary[0]}]{binary[1:]}"
    _, pid_output = target.execute(
        f"p=; for c in /proc/[0-9]*/cmdline; do "
        f"grep -qa '{pattern}' $c 2>/dev/null && p=$(echo $c | cut -d/ -f3) && break; "
        f"done; kill -{signal} $p 2>/dev/null; echo $p"
    )
    assert pid_output.strip(), f"Failed to find {binary} to send signal {signal}"


_LMCONTROL_TIMEOUT_S = 10.0
_LMCONTROL_POLL_S = 0.2


def _lmcontrol(target, lmcontrol_path, run_target):
    """Send a Run Target request.

    Retry until control_daemon accepts it or the timeout ends.
    control_daemon creates the control socket only after the launch manager starts it.
    On slow targets, such as arm64 QEMU, this can take more than the startup sleep.
    """
    deadline = time.monotonic() + _LMCONTROL_TIMEOUT_S
    while True:
        exit_code, _ = target.execute(f"{lmcontrol_path} {run_target}")
        if exit_code == 0:
            return
        if time.monotonic() >= deadline:
            break
        time.sleep(_LMCONTROL_POLL_S)
    assert exit_code == 0, f"lmcontrol {run_target} failed for {_LMCONTROL_TIMEOUT_S} s"


def _step(description):
    print(f"\n--- Step: {description} ---")


@add_test_properties(
    partially_verifies=[],
    test_type="interface-test",
    derivation_technique="explorative-testing",
)
def test_examples(target, setup_test, remote_test_dir):
    """
    Objective: Verifies the example demo runs end-to-end without crashing.

    Starts the launch manager, transitions to Running (all example apps start), back to Startup,
    then back to Running where a process crash and a supervision failure are injected.
    Expected Behaviour: All Run Target transitions complete, crash and supervision failure each
    trigger recovery to the fallback Run Target, and the launch manager stays alive throughout.
    """
    lm_path = str(remote_test_dir / "launch_manager")
    lmcontrol_path = str(remote_test_dir / "lmcontrol")
    new_config_path = str(remote_test_dir / "etc/lifecycle_demo_test.bin")

    _step("Starting launch manager (Startup)")

    lm_proc = target.execute_async(
        lm_path, cwd=str(remote_test_dir), args=["-c", new_config_path]
    )

    time.sleep(1.0)
    assert lm_proc.is_running(), "Launch manager exited unexpectedly during Startup"

    _step("Transitioning to RunTarget Running")
    _lmcontrol(target, lmcontrol_path, "Running")
    time.sleep(2.0)
    assert lm_proc.is_running(), "Launch manager exited unexpectedly during Running"
    _assert_running(target, *_DEMO_APPS)
    _assert_running(target, _HMON_CONFIG_FILE)

    _step("Transitioning back to RunTarget Startup")
    _lmcontrol(target, lmcontrol_path, "Startup")
    time.sleep(1.0)
    assert lm_proc.is_running(), (
        "Launch manager exited unexpectedly after returning to Startup"
    )

    _step("Transitioning to RunTarget Running again")
    _lmcontrol(target, lmcontrol_path, "Running")
    time.sleep(2.0)
    assert lm_proc.is_running(), (
        "Launch manager exited unexpectedly during second Running"
    )
    _assert_running(target, *_DEMO_APPS)
    _assert_running(target, _HMON_CONFIG_FILE)

    _step(
        "Killing cpp_health_monitor_supervised_app (SIGKILL) — expecting recovery to fallback_run_target"
    )
    _send_signal(target, "cpp_health_monitor_supervised_app", "9")
    time.sleep(2.0)
    assert lm_proc.is_running(), (
        "Launch manager exited unexpectedly after cpp_health_monitor_supervised_app crash"
    )
    _assert_not_running(target, "cpp_health_monitor_supervised_app")

    _step("Transitioning to RunTarget Running after crash recovery")
    _lmcontrol(target, lmcontrol_path, "Running")
    time.sleep(2.0)
    assert lm_proc.is_running(), (
        "Launch manager exited unexpectedly during third Running"
    )
    _assert_running(target, *_DEMO_APPS)
    _assert_running(target, _HMON_CONFIG_FILE)

    _step(
        "Triggering supervision failure on cpp_health_monitor_supervised_app (SIGUSR1) — expecting recovery to fallback_run_target"
    )
    _send_signal(target, "cpp_health_monitor_supervised_app", "USR1")
    time.sleep(2.0)
    assert lm_proc.is_running(), (
        "Launch manager exited unexpectedly after supervision failure"
    )
    _assert_not_running(target, "cpp_health_monitor_supervised_app")

    _step("Stopping launch manager (SIGTERM)")
    # Note: Cannot use lm_proc.stop() as the lm_proc.pid() is not the pid of the launch manager process itself
    # when running the test via qemu
    _send_signal(target, "launch_manager", "TERM")
    time.sleep(1)
    assert not lm_proc.is_running(), "Launch manager did not stop after SIGTERM"
