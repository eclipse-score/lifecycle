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

## QNX

On QNX, each `tracePoint()` call inserts a user event (`_NTO_TRACE_USERFIRST`, with the label as text) into the QNX
kernel trace. The `tracelogger` of the QNX SDP is included in the `x86_64-qnx` QEMU image, and is only started by the
integration tests when `--config=bench` is used (it sets `SCORE_KERNEL_TRACE=1`, see `qnx_kernel_trace` in
[`tests/utils/plugins/integration.py`](../utils/plugins/integration.py)).
After the test, the trace is copied from the VM into the test outputs and can be decoded on the host.

### Requirements

- QNX SDP 8.0 with a license (for `traceprinter`), and QEMU, as for any QNX integration test, see the
  [README](../../README.md#integration-tests).

### 1. Run the integration test

```sh
bazel test --config=x86_64-qnx --config=bench \
    --cache_test_results=no \
    //tests/integration/smoke:smoke_qemu
```

The trace is written to `bazel-testlogs/tests/integration/smoke/smoke_qemu/test.outputs/kernel_trace.kev`
(`outputs.zip` in the same directory, if the test is run on a remote executor).
Without `--config=bench` the `tracelogger` is not started and no file is written.

### 2. View the trace

```sh
source <path-to-sdp>/qnxsdp-env.sh      # sets QNX_HOST and QNX_TARGET
traceprinter -f bazel-testlogs/tests/integration/smoke/smoke_qemu/test.outputs/kernel_trace.kev > trace.txt
grep USREVENT trace.txt
```

The file contains all kernel events of the run, so `trace.txt` is large (about 2 million lines for the smoke test).
The `tracePoint()` events are the `USREVENT` lines, with the label in `STR`:

```
t:0x5b7dbfe90 CPU:01 USREVENT        :EVENT:0            STR:"lm:run_begin", d0:0x723a6d6c ...
t:0x5b7e12ced CPU:00 USREVENT        :EVENT:0            STR:"lm:config_loader_start", ...
```

`t` is the kernel timestamp. The labels are the same as on Linux.
`traceprinter` does not print `STR` for labels of exactly 32 characters (for example
`lm:create_process_components_end`); the label is then only in the `d0`, `d1`, ... words (ASCII, little endian).
The Momentics IDE (System Profiler) can also open the `.kev` file.

### Notes

- `tracelogger` records until the test ends (at most one hour) into `/dev/shmem` of the VM, which uses the VM's RAM.
  The image of `x86_64-qnx` has 1 GB of RAM, and the smoke test produces about 27 MB.
- The tests use one VM per test, so each test has its own trace file.
