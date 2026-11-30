<!-- ----------------------------------------------------------------------------
  Copyright (c) 2026 Contributors to the Eclipse Foundation

  See the NOTICE file(s) distributed with this work for additional
  information regarding copyright ownership.

  This program and the accompanying materials are made available under the
  terms of the Apache License Version 2.0 which is available at
  https://www.apache.org/licenses/LICENSE-2.0

  SPDX-License-Identifier: Apache-2.0
----------------------------------------------------------------------------- -->

## Running the integration tests

To run all tests, simply run `bazel test //tests/integration/... --config=x86_64-linux`

Every `integration_test` in a `BUILD` file creates two test targets:

| Target        | Config                   | Where the test runs |
|:--------------|:-------------------------|:--------------------|
| `<name>`      | `x86_64-linux` or `host` | In a Docker container, or on the host (see [Debugging](#debugging)) |
| `<name>_qemu` | `x86_64-qnx`             | On QNX 8 in QEMU    |

Each target is compatible only with its configs, so a `...` pattern skips the others:

```sh
bazel test //tests/integration/... --config=x86_64-linux
bazel test //tests/integration/... --config=x86_64-qnx
```

The QNX tests need the QNX credentials, the QNX license and QEMU as described in [Building](../../README.md#building).
QEMU uses KVM if `/dev/kvm` is available.
The `_qemu` targets are tagged `exclusive`, because QEMU uses a fixed port, so Bazel runs them one at a time.

To run one test target, or only the test functions that match a pytest `-k` expression:

```sh
bazel test //tests/integration/health_monitor:hm_feature --config=x86_64-linux --test_arg=-k --test_arg=deadline
bazel test //tests/integration/health_monitor:hm_feature_qemu --config=x86_64-qnx --test_arg=-k --test_arg=deadline
```

Bazel writes the output and the results of a test target to `bazel-testlogs/<package>/<target>/test.log` and `test.xml`.
More options are listed in [Test Options](../README.md).

## Config

Currently the following configs are supported:
- `host`
- `x86_64-linux`
- `x86_64-qnx`

## Requirement traceability

Each test links the requirements it verifies with `@add_test_properties` from `attribute_plugin` (`partially_verifies`, `test_type`, `derivation_technique`), and its docstring is the mandatory test description.
The decorator writes these properties, with the file and line of the test, into `test.xml`, from which the documentation build links the tests to the requirements.

## Debugging

Using `config=host`, `--sandbox_add_mount_pair=/tmp`, and `--compilation_mode=dbg` tests and their binaries will be written to `/tmp/tests/`. From the test name directory, launch manager can be started with gdb using the following command: `sudo gdb --args ./launch_manager -c etc/<config-name>.bin`. This should load debug symbols and allow breakpoints to be set. If `layout src` fails to load source files, use `dir <path-to-repo>` to point gdb to the correct location

## Health Monitor feature tests

`health_monitor/` tests the supervision chain end to end: a heartbeat, deadline or logic monitor in the application detects a supervision failure, the Health Monitor stops the alive notifications, and the Launch Manager detects the loss of liveliness, kills the application and executes the recovery action, which activates `fallback_run_target`.
Every test runs for both Health Monitor implementations, parametrized with `LANGUAGES`: `cpp` (native C++, `hm_app_cpp`) and `rust` (`hm_app_rust`).

| File | Content |
|:-----|:--------|
| `test_checkpoint.py`, `test_deadline.py`, `test_logical.py` | Per monitor: correct reporting does not trigger the recovery action, each kind of violation does |
| `test_liveliness.py` | An application stopped as a whole with SIGSTOP triggers the recovery action |
| `test_recovery_action.py` | The recovery action configured for a component; a strict `xfail` while the Launch Manager ignores it, see `score/launch_manager/docs/product_documentation/known_limitations.rst`; once the Launch Manager supports it, the test fails as `XPASS(strict)` and the marker is to be removed |
| `hm_fixtures.py` | pytest plugin: the Launch Manager session, the `hm_app` fixture, the timeouts and the requirement lists |
| `hm_app.cpp`, `hm_app.rs` | Test applications with the same command line and behavior, see the usage comment at the top of each |
| `config.json` | Launch Manager configuration: one component and one Run Target per language and scenario |

All test modules form the one target `hm_feature` (`hm_feature_qemu`), so that one container or VM and one Launch Manager serve the whole session:

- `hm_plugin` in `BUILD` loads `hm_fixtures.py` and passes `--keep-target`, see [Test-specific plugins](../utils/plugins/README.md#test-specific-plugins).
  The session fixture `launch_manager` deploys the binaries once and starts the Launch Manager.
  At the end it activates the Run Target `TestEnd`, whose `verification_process test_end` ends the Launch Manager, and expects the exit code 0.
- `hm_app(lang, scenario)` returns the application of the component `hm_<lang>_<scenario>` in the Run Target `rt_hm_<lang>_<scenario>`:
  - `start()` activates that Run Target with `lmcontrol` and waits for the PID file `<component>.pid`;
  - `inject_fault()` sends SIGUSR1, on which the application violates its supervision once, as selected by `--fault`;
  - `assert_no_recovery()` checks for a time window that the fallback Run Target is not activated and the application keeps running;
  - `assert_recovery()` waits for the file `fallback_reached`, written by `fallback_marker` in the fallback Run Target, and checks that the application was killed: it did not write `<component>.exited`, which it does when it ends gracefully.
- After each test, the fixture activates `Startup` again and waits until the applications of the test have ended.

A negative test has this shape, so a misconfigured application cannot make it pass:

```python
app = hm_app(lang, "heartbeat_missing")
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

1. A new monitor or fault goes into `hm_app.cpp` and `hm_app.rs` in the same change, including the usage comment.
   After the fault the application keeps running, and every sleep stays short (see `kMaxSleepSlice` and `MAX_SLEEP_SLICE`), so that SIGTERM ends it within `shutdown_timeout_ms` and the `.exited` check can tell a kill from a graceful stop.
2. Add to `config.json`, for each language, a component `hm_<lang>_<scenario>` with its `binary_name` (`hm_app_cpp` or `hm_app_rust`) and `process_arguments`, and `PROCESSIDENTIFIER` and `IDENTIFIER` set to the component name, plus a Run Target `rt_hm_<lang>_<scenario>` that depends on `control_daemon` and the component.
3. Write one test function per behavior, parametrized with `LANGUAGES` and decorated with `@add_test_properties`, with `partially_verifies` taken from the requirement lists in `hm_fixtures.py`; a new test module goes into `srcs` of `hm_feature`.
   Do not import `setup_test`: it would deploy the binaries again before every test, under the running Launch Manager.
4. Wait with `wait_until` and observe a time window with `assert_stays_false` from `tests/utils/testing_utils/target_utils.py`, never with fixed sleeps.
   The timing of the scenarios (the ranges in the test applications, `alive_supervision` in `config.json`, the timeouts in `hm_fixtures.py`) is tuned together to tolerate stalls of the whole target of up to about 1 s, which occur on QEMU; the comments at these constants explain how.

Debugging: `--test_arg=-k --test_arg="deadline and rust"` selects the tests of one monitor and language.
`test.log` contains the output of the Launch Manager and of the applications it starts (lines with `[launch_manager]`); `--test_output=all` prints it.
The failure messages name the component.
Since all tests share one Launch Manager, a test that ends it makes every later test fail with `Launch Manager ended in an earlier test`; look at the first failure.

## Launch Manager self health check

`lm_self_health_check/` tests that the Launch Manager notifies the external watchdog device configured under `watchdog` in its configuration.
Neither the Docker container nor the QEMU image has a watchdog device, so the test emulates one:

- `libfake_watchdog.so` (`fake_watchdog.c`) is loaded with `LD_PRELOAD` into the Launch Manager only.
  It intercepts `open()` of the path in `FAKE_WATCHDOG_DEVICE`, which equals `watchdog.device_file_path` in `config.json`, and emulates `ioctl()` with the `WDIOC_*` requests, `write()` and `close()` on the returned descriptor; all other calls go on to libc.
- It appends every call on the device to the file in `FAKE_WATCHDOG_LOG` (`fake_watchdog.log` in the test directory) as `<monotonic ms> <event>`, for example `keepalive`; timeouts are logged in milliseconds on Linux and QNX.
  The events are listed at the top of `fake_watchdog.c`.
- The tests read that log. They check that the Launch Manager sets the configured timeout, enables the watchdog and notifies it with gaps shorter than the timeout, and that no notification arrives while the Launch Manager is stopped with SIGSTOP for longer than the timeout.

Each test deploys the binaries with `setup_test`, starts its own Launch Manager and ends it with SIGTERM.
`test.log` contains a summary of the fake watchdog log for each test.
