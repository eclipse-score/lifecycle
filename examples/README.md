<!-- ----------------------------------------------------------------------------
  Copyright (c) 2026 Contributors to the Eclipse Foundation

  See the NOTICE file(s) distributed with this work for additional
  information regarding copyright ownership.

  This program and the accompanying materials are made available under the
  terms of the Apache License Version 2.0 which is available at
  https://www.apache.org/licenses/LICENSE-2.0

  SPDX-License-Identifier: Apache-2.0
----------------------------------------------------------------------------- -->

# Demo Setup

## Running the Demo Verification

Execute `bazel test //examples/... --config=<...> --test_output=all --test_arg=-s` to build all dependencies and run the automated demo verification.

The extra flags make the `_step()` markers from `test_examples.py` visible in the Bazel output instead of leaving them under pytest capture.

The test verifies the following scenarios end-to-end:

- Launch manager starts and enters `Startup` Run Target
- Transition to `Running` — all demo apps start
  A second `cpp_health_monitor_supervised_app` starts with `-c etc/hmon_config.json` and loads its monitors from the file.
- Transition back to `Startup` — all demo apps stop
- Transition to `Running` again
- Process crash: `cpp_health_monitor_supervised_app` is killed with SIGKILL — recovery to `fallback_run_target` is triggered
- Transition to `Running` again
- Supervision failure: `cpp_health_monitor_supervised_app` receives SIGUSR1 to misreport checkpoints — recovery to `fallback_run_target` is triggered
- Launch manager is stopped gracefully with SIGTERM

## Example Applications

| Application | Description |
|---|---|
| `cpp_alive_supervised_app` | C++ app demonstrating the C++ Alive API |
| `c_alive_supervised_app` | C app demonstrating the C Alive API |
| `rust_health_monitor_supervised_app` | Rust app with deadline, heartbeat and logic monitoring (Health Monitor) and crash recovery |
| `cpp_health_monitor_supervised_app` | C++ app with deadline, heartbeat and logic monitoring (Health Monitor) and crash recovery. With `-c <file>`, it loads the monitors from a JSON file instead of building them in code |
| `cpp_lifecycle_app` | C++ app demonstrating basic lifecycle management via `run_application`, with options to simulate a crash (`-c`) or a start-up failure (`-s`) |
| `control_daemon` | State Manager app for requesting Run Target transitions |
| `lmcontrol` | CLI that sends a Run Target request to `control_daemon` (`lmcontrol <RunTargetName>`) |

## Launch Manager Configuration

See the [Launch Manager Configuration](demo_verification/lifecycle_demo_test.json) for the demo scenario.

## Demo Logging

The demo deploys [logging.json](demo_verification/logging.json) to the test's `etc/` directory, where `mw::log` applies it on top of the global test configuration (`/etc/ecu_logging_config.json`).
Log levels are set per context under `contextConfigs`: edit the `LM` entry to change the Launch Manager log level, or add an entry for another context.
Contexts without an entry follow `logLevelThresholdConsole` from the global configuration.
