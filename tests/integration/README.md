<!-- ----------------------------------------------------------------------------
  Copyright (c) 2026 Contributors to the Eclipse Foundation

  See the NOTICE file(s) distributed with this work for additional
  information regarding copyright ownership.

  This program and the accompanying materials are made available under the
  terms of the Apache License Version 2.0 which is available at
  https://www.apache.org/licenses/LICENSE-2.0

  SPDX-License-Identifier: Apache-2.0
----------------------------------------------------------------------------- -->

How to run the integration tests is described in the [README](../../README.md#integration-tests).

## Debugging

Using `config=host`, `--sandbox_add_mount_pair=/tmp`, and `--compilation_mode=dbg` tests and their binaries will be written to `/tmp/tests/`. From the test name directory, launch manager can be started with gdb using the following command: `sudo gdb --args ./launch_manager -c etc/<config-name>.bin`. This should load debug symbols and allow breakpoints to be set. If `layout src` fails to load source files, use `dir <path-to-repo>` to point gdb to the correct location

## Health Monitor feature tests

`health_monitor/` tests the supervision chain end to end.
A monitor in the application detects a supervision failure, and the Health Monitor stops the alive notifications.
The Launch Manager detects the loss of liveliness, kills the application and activates `fallback_run_target`.
Every test runs for both Health Monitor implementations, parameterized with `LANGUAGES`: `cpp` (native C++, `hm_app_cpp`) and `rust` (`hm_app_rust`).

| File | Content |
|:-----|:--------|
| `test_checkpoint.py`, `test_deadline.py`, `test_logical.py` | Per monitor: correct reporting does not trigger the recovery action, each kind of violation does |
| `test_liveliness.py` | An application stopped as a whole with SIGSTOP triggers the recovery action |
| `conftest.py` | Fixtures: the Launch Manager session, the isolation of each test and `hm_app` |
| `hm_helpers.py` | `LANGUAGES`, the Launch Manager session and the test application with their assertions; test modules import from here, never from `conftest.py` |
| `hm_app.cpp`, `hm_app.rs` | Harness of the test applications: command line, signals and PID files, see the header of each |
| `scenarios.h`, `scenarios.cpp`, `scenarios.rs` | Health Monitor scenarios of the test applications |
| `config.json` | Launch Manager configuration: one component and one Run Target per language and scenario |

All test modules form the one target `hm_feature` (`hm_feature_qemu`), so that one container or VM and one Launch Manager serve the whole session:

- pytest loads `conftest.py`, which is in `data` of `hm_feature`, for the test modules of this directory.
  `args` of `hm_feature` passes `--keep-target`, so that the ITF `target` fixture lives for the whole session.
  The session fixture `launch_manager` deploys the binaries once and starts the Launch Manager.
  At the end it activates the Run Target `TestEnd`, whose `verification_process test_end` ends the Launch Manager, and expects the exit code 0.
- `hm_app(language, scenario)` returns the application of the component `hm_<language>_<scenario>` in the Run Target `rt_hm_<language>_<scenario>`:
  - `start()` activates that Run Target with `lmcontrol` and waits for the PID file `<component>.pid`;
  - `inject_fault()` sends SIGUSR1, on which the application violates its supervision once, as selected by `--fault`;
  - `assert_no_recovery()` checks for a time window that the fallback Run Target is not activated and the application keeps running;
  - `assert_recovery()` waits for the file `fallback_reached`, written by `fallback_marker` in the fallback Run Target.
    It checks the cause: after the fault, the Launch Manager logged `Alive Supervision ( <component> ) switched to EXPIRED`.
    It also checks that the application was killed: it did not write `<component>.exited`, which it does only when it ends gracefully.
- After each test, the fixture activates `Startup` again and waits until the applications of the test have ended.

A negative test has this shape, so a misconfigured application cannot make it pass:

```python
app = hm_app(language, "heartbeat_missing")
app.start()
app.assert_no_recovery()
app.inject_fault()
app.assert_recovery()
```

The test applications take `--monitor=<monitor> [--fault=<fault>]`:

| `--monitor` | Correct reporting | `--fault`, once on SIGUSR1 |
|:------------|:------------------|:---------------------------|
| `heartbeat` | Heartbeats within the allowed range | `missing`: no heartbeat for longer than the range and the alive supervision allow; `too_frequent`: an additional heartbeat shortly after a regular one |
| `deadline`  | Deadlines stopped within the allowed range | `too_early`: the deadline stops right after its start; `not_stopped`: the deadline is never stopped |
| `logic`     | Transitions through the cycle `idle`, `working`, `reporting` | `invalid_transition`: one transition skips a state; `unknown_state`: one transition to a state that is not in the graph |

To add a scenario:

1. Add a new monitor or fault to the scenarios and the harness of both languages in the same change, including the usage in the header of `hm_app.cpp` and `hm_app.rs`.
   After the fault the application keeps running.
   It must notice SIGTERM well within `shutdown_timeout_ms`, so that the `.exited` check can tell a kill from a graceful stop.
2. Add to `config.json`, for each language, a component `hm_<language>_<scenario>` and a Run Target `rt_hm_<language>_<scenario>` that depends on `control_daemon` and the component.
   The component sets `binary_name` (`hm_app_cpp` or `hm_app_rust`), `process_arguments`, and `PROCESSIDENTIFIER` and `IDENTIFIER` to the component name.
3. Write one test function per behavior, parameterized with `LANGUAGES` and decorated with `@add_test_properties`, which lists the requirement IDs as strings.
   A new test module goes into `srcs` of `hm_feature`.
   Do not import `setup_test`: it would deploy the binaries again before every test, under the running Launch Manager.
4. Wait with `wait_until` and observe a time window with `assert_stays_false` from `tests/utils/testing_utils/target_utils.py`, never with fixed sleeps.
   The ranges in the scenarios, `alive_supervision` in `config.json` and the timeouts in `hm_helpers.py` are tuned together to tolerate stalls of the whole target of up to about 1 s, which occur on QEMU.

Debugging: `--test_arg=-k --test_arg="deadline and rust"` selects the tests of one monitor and language.
`test.log` contains the output of the Launch Manager and of the applications it starts (lines with `[launch_manager]`); `--test_output=all` prints it.
Since all tests share one Launch Manager, a test that ends it makes every later test fail with `Launch Manager ended in an earlier test`; look at the first failure.

## Launch Manager self health check

`lm_self_health_check/` tests that the Launch Manager services its watchdog cyclically, and only while its control loop runs.

- `test_watchdog.cpp` implements the watchdog interface of the Launch Manager.
  It appends each `init`, `service` and `deinit` to the file in `TEST_WATCHDOG_LOG` as `<monotonic ms> <event>`.
- `launch_manager_with_watchdog` from `tests/utils/bazel/integration.bzl` builds the Launch Manager with it through a transition of `//config:watchdog_impl`, for this test only.
  Other tests keep the default watchdog.
- `libblock_output.so` (`block_output.c`) is loaded with `LD_PRELOAD` into the Launch Manager only.
  While the file in `BLOCK_OUTPUT_FILE` exists, it blocks every write of the main thread, which runs the control loop, to stdout or stderr.
  The blocked thread logs a poll every 100 ms to the same file, which shows that the process still runs.
- The hang test requests a Run Target with `lmcontrol`, so that the control loop logs and hangs, and checks that the service calls stop for longer than `MAX_SERVICE_GAP_MS` before the block is released.
  Writes of other Launch Manager threads also stall while the block holds, because `mw::log` writes its output under one mutex.
  The hang is injected outside the watchdog, so a watchdog that services itself, for example from its own thread, fails the test if that thread does not log.
- The watchdog interface has no timeout, so the tests use `MAX_SERVICE_GAP_MS` as the largest allowed gap between two service calls.

Each test deploys the binaries with `setup_test`, starts its own Launch Manager and ends it with SIGTERM.
`test.log` contains a summary of the watchdog log for each test.
