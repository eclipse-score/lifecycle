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
The application violates its supervision, the Health Monitor stops the alive notifications, and the Launch Manager kills the application and activates `fallback_run_target`.
Every test runs for the C++ and the Rust Health Monitor (`LANGUAGES`).

All tests are in the target `hm_feature` and share one Launch Manager for the whole session (fixtures in `conftest.py`).
A test starts the Run Target of its scenario, checks that correct reporting triggers no recovery, injects a fault with SIGUSR1 and checks the recovery:

```python
app = hm_app(language, "heartbeat_missing")
app.start()
app.assert_no_recovery()
app.inject_fault()
app.assert_recovery()
```

The test applications `hm_app.cpp` and `hm_app.rs` take `--monitor=<monitor> [--fault=<fault>]`:

| `--monitor` | `--fault` |
|:------------|:----------|
| `heartbeat` | `missing`, `too_frequent` |
| `deadline`  | `too_early`, `not_stopped` |
| `logic`     | `invalid_transition`, `unknown_state` |

To add a scenario:

1. Implement it for both languages in `scenarios.cpp`, `scenarios.rs` and the command line of `hm_app.cpp` and `hm_app.rs`.
2. Add a component `hm_<language>_<scenario>` and a Run Target `rt_hm_<language>_<scenario>` for each language to `config.json`.
3. Add a test parameterized with `LANGUAGES`; a new test module goes into `srcs` of `hm_feature`.
   Don't use `setup_test`, because the binaries are deployed once per session.

The timing in the scenarios, `config.json` and `hm_helpers.py` is tuned together to tolerate stalls of about 1 s on QEMU.
If a test ends the Launch Manager, all later tests fail; look at the first failure.

## Launch Manager self health check

`lm_self_health_check/` tests that the Launch Manager services its watchdog cyclically, and only while its control loop runs.

- `test_watchdog.cpp` is a test watchdog that logs every `init`, `service` and `deinit` call.
  `launch_manager_with_watchdog` builds the Launch Manager with it, for this test only.
- `block_output.c` is preloaded into the Launch Manager and blocks the writes of its main thread, so the control loop hangs while the process keeps running.

The tests check the gaps between the service calls against `MAX_SERVICE_GAP_MS`.
Limitation: `mw::log` writes under one mutex, so a watchdog serviced from its own thread passes the hang test if that thread logs.

# Kernel tracing

The Launch Manager marks milestones (config loading, graph creation, graph transitions, ...) with `tracePoint()`, see
[`kernel_trace.hpp`](../../score/launch_manager/src/daemon/src/common/kernel_trace.hpp).
`tracePoint()` is only active when compiled in with `--config=bench`.

## Linux

On Linux, each `tracePoint()` call writes to the ftrace `trace_marker` file, so it shows up as a `print` event in the
kernel trace.

### Requirements

- Linux with tracefs mounted at `/sys/kernel/tracing`.
  If it is missing: `sudo mount -t tracefs nodev /sys/kernel/tracing`.
  (The Launch Manager also falls back to `/sys/kernel/debug/tracing`, but the Docker mount below only
  covers `/sys/kernel/tracing`.)
- Docker, as for any integration test on `--config=x86_64-linux`.

### 1. Configuring the kernel

```sh
TRACEFS=/sys/kernel/tracing
sudo sh -c "echo 0 > $TRACEFS/tracing_on"
sudo sh -c "echo > $TRACEFS/trace"                      # clear the buffer
sudo sh -c "echo 16384 > $TRACEFS/buffer_size_kb"       # per CPU, avoids dropped events
sudo sh -c "echo 1 > $TRACEFS/tracing_on"
```

## 2. Run the integration test

Pick any `integration_test` target, e.g. `smoke`:

```sh
bazel test --config=x86_64-linux --config=bench \
    --cache_test_results=no \
    --test_output=all \
    //tests/integration/smoke:smoke
```

Pay special attention to these arguments:
- `--config=bench` defines `ENABLE_KERNEL_TRACE_EVENTS`.
- `--config=bench` also sets `SCORE_KERNEL_TRACE=1`, which mounts tracefs into the container (if the host has it).
- `--cache_test_results=no` makes sure the test actually runs.

## 3. View the trace

```sh
sudo sh -c "echo 0 > $TRACEFS/tracing_on"
sudo cat $TRACEFS/trace | grep -E "tracing_mark_write|sched_process_exec"
```

An example trace looks like this:
```
launch_manager-23345   [003] ...1. 16091.603488: tracing_mark_write: lm:run_begin
launch_manager-23345   [003] ...1. 16091.603506: tracing_mark_write: lm:config_loader_start
launch_manager-23345   [003] ...1. 16091.603573: tracing_mark_write: lm:config_loader_end
launch_manager-23345   [003] ...1. 16091.605320: tracing_mark_write: lm:create_process_components_begin
launch_manager-23345   [003] ...1. 16091.605909: tracing_mark_write: lm:create_process_components_end
launch_manager-23345   [003] ...1. 16091.605910: tracing_mark_write: lm:create_graph_begin
launch_manager-23345   [003] ...1. 16091.606102: tracing_mark_write: lm:create_graph_end
launch_manager-23345   [003] ...1. 16091.606153: tracing_mark_write: lm:pgm_initialized
launch_manager-23345   [003] ...1. 16091.610217: tracing_mark_write: lm:control_provider_initialized
launch_manager-23345   [003] ...1. 16091.610228: tracing_mark_write: lm:graph_transition_started
launch_manager-23345   [003] ...1. 16091.623541: tracing_mark_write: lm:graph_transition_complete
launch_manager-23345   [003] ...1. 16091.623984: tracing_mark_write: lm:graph_transition_started
launch_manager-23345   [003] ...1. 16091.626282: tracing_mark_write: lm:graph_transition_complete
launch_manager-23345   [003] ...1. 16091.627812: tracing_mark_write: lm:graph_transition_started
launch_manager-23345   [003] ...1. 16091.706188: tracing_mark_write: lm:graph_transition_complete
launch_manager-23345   [006] ...1. 16091.757255: tracing_mark_write: lm:graph_transition_cancelled
launch_manager-23345   [006] ...1. 16091.757266: tracing_mark_write: lm:graph_transition_started
launch_manager-23345   [006] ...1. 16091.782538: tracing_mark_write: lm:graph_transition_complete
launch_manager-23345   [006] ...1. 16091.883128: tracing_mark_write: lm:run_end
```

The text after `tracing_mark_write:` is the label passed to `tracePoint()`.

## 4. Save the trace for later analysis

```sh
sudo cp $TRACEFS/trace /tmp/lm_trace.txt
```

## 5. Clean up

```sh
sudo sh -c "echo 0 > $TRACEFS/events/sched/sched_process_exec/enable"
sudo sh -c "echo 0 > $TRACEFS/events/sched/sched_process_exit/enable"
sudo sh -c "echo > $TRACEFS/trace"
```
