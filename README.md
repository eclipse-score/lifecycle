<!-- ----------------------------------------------------------------------------
  Copyright (c) 2026 Contributors to the Eclipse Foundation

  See the NOTICE file(s) distributed with this work for additional
  information regarding copyright ownership.

  This program and the accompanying materials are made available under the
  terms of the Apache License Version 2.0 which is available at
  https://www.apache.org/licenses/LICENSE-2.0

  SPDX-License-Identifier: Apache-2.0
----------------------------------------------------------------------------- -->

# Lifecycle & Health

## Overview

[![Lifecycle Feature](https://img.shields.io/badge/Eclipse-Score-orange.svg)](https://eclipse-score.github.io/score/main/features/lifecycle/index.html)

Portable and high-performance implementation of the Lifecycle feature for the S-CORE project.

High level functionality provided by Lifecycle:

* **Launch Manager**
    * **Portability**: LaunchManager works with multiple operating systems including Linux and QNX8.
    * **Component Lifecycle Control**: Spawning and terminating OS processes according to their configured parameters (executable path, user/group identity, environment, scheduling policy, etc.).
    * **Run Target Management**: Determining which components are active at any given time by activating and deactivating named Run Targets in response to requests from a StateManager.
    * **Dependency Resolution**: Ensuring components start and stop in the correct order based on declared startup and shutdown dependencies.
    * **Failure Recovery**: Detecting unexpected process termination and executing configured recovery actions such as restarting a component or switching to a recovery Run Target.
    * **External Watchdog Integration**: Integrate custom watchdog connection via bazel label flag.
* **Health Monitor**
    * **Supervision Types**: Supports Heartbeat, Deadline, and Logical supervision to verify the timing and control flow of process execution.
    * **Alive Notifications**: Supervision results are translated into alive notifications sent to the Launch Manager to communicate supervision status and report failures.

## Public APIs

![High Level Overview](lifecycle_overview.drawio.svg)

**Health Monitoring API**

```
//score/health_monitor:health_monitoring_cc
//score/health_monitor:health_monitoring_rust
```

The Health Monitoring library provides APIs for the following supervisions:
* Heartbeat Supervision
* Deadline Supervision
* Logical Supervision

These supervision results are translated to alive notifications that are sent to the Launch Manager via its *Alive API*.

See the [C++ Supervised Example Application](examples/cpp_health_monitor_supervised_app) and [Rust Supervised Example Application](examples/rust_health_monitor_supervised_app).

**Alive API**

```
//score/launch_manager:alive_cc
//score/launch_manager:alive_rust
```

The *Alive API* allows applications to report alive notifications to the Launch Manager.
Applications may either use the higher-level *Health Monitoring APIs* or directly report alive notifications to the Launch Manager via the *Alive API*.

**Lifecycle API**

```
//score/launch_manager:lifecycle_cc
//score/launch_manager:lifecycle_rust
```

Applications can report the *Running state* to the Launch Manager to signal that initialization is finished and dependent applications can now be started.

Applications may either use the higher-level [``score::mw::lifecycle::Application``](score/launch_manager/src/lifecycle_client/src/application.h) API or the lower-level [``score::mw::lifecycle::report_running``](score/launch_manager/src/lifecycle_client/src/report_running.h) function.

See examples [Application Example](examples/cpp_lifecycle_app) and [report_running example](examples/cpp_health_monitor_supervised_app).

**Control API**

```
//score/launch_manager:control_cc
```

The *Control API* is intended for implementing a State Manager that controls which *Run Target* is currently active.

See the [Example StateManager](examples/control_application).

**Launch Manager**

```
//score/launch_manager:launch_manager
```

The *launch_manager* target contains the daemon executable.

The Launch Manager is configured with a JSON file that is compiled to a binary format using the bazel macro:

```starlark
load("//:defs.bzl", "launch_manager_config")

launch_manager_config(
    name = "examples_test_config",
    config = ":lifecycle_demo_test.json",
    flatbuffer_out_dir = "etc",
)
```

See the [demo scenario](examples/demo_verification) for an example.

**Mocks**

```
//score/launch_manager:mock_application_context_cc
//score/launch_manager:mock_lifecycle_cc
//score/launch_manager:mock_report_running_cc
```

## Documentation

* [Lifecycle Feature Documentation](https://eclipse-score.github.io/score/main/features/lifecycle/index.html)
* [Lifecycle Module Documentation](https://eclipse-score.github.io/lifecycle/main/)

## Getting Started

### Building

It is recommended to use the devcontainer for building the project. See [eclipse-score/devcontainer/README.md#inside-the-container](https://github.com/eclipse-score/devcontainer/blob/main/README.md) for setup instructions.

Build all components for different platforms:

**QNX**

Building and testing for QNX requires a QNX license.
If you don't have a QNX license, you can get a free non-commercial license by following [this guide](https://qnx.github.io/codelabs/get-non-commercial-qnx-license/index.html#0).

The QNX toolchain (QNX SDP 8.0.5) is automatically downloaded when building for QNX.
SDP 8.0.5 is hosted as a private GitHub release asset in [eclipse-score/qnx_sdp_pkg](https://github.com/eclipse-score/qnx_sdp_pkg), so the download needs a GitHub token with read access to that repository.
Provide it via one of the environment variables `SCORE_GITHUB_TOKEN`, `GITHUB_TOKEN` or `GH_TOKEN`, or via a `~/.netrc` entry:

```
machine api.github.com
login <GitHub user>
password <GitHub token>
```

For details see [Authenticate QNX package downloads](https://github.com/eclipse-score/bazel_cpp_toolchains/blob/v1.1.0/docs/consumers/qnx_authentication.md).
If you can't get access to the private package, build and provide your own SDP as described in [Use your own SDP](https://github.com/eclipse-score/bazel_cpp_toolchains/blob/v1.1.0/docs/consumers/qnx_integration.md#use-your-own-sdp).
Downloads from `qnx.com` (e.g. when using your own SDP hosted there) additionally need your myQNX credentials, either in `~/.netrc` (`machine qnx.com`) or as environment variables `SCORE_QNX_USER` and `SCORE_QNX_PASSWORD`.

If the automatic download via Bazel fails for some reason you can also provide the manually downloaded file in a directory which you then pass via the `--distdir` command line option.

Make sure your QNX license file is available as /opt/score_qnx/license/licenses (e.g. by copying it from your ~/.qnx/license/licenses)

```sh
bazel build --config=x86_64-qnx //score/...
bazel build --config=arm64-qnx //score/...
```

Unit and integration tests via [QEMU](https://www.qemu.org/):

Outside the devcontainer QEMU has to be installed (e.g. `sudo apt install qemu-system-x86 qemu-system-arm`).

```sh
bazel test --config=x86_64-qnx //score/... //tests/integration/...
bazel test --config=arm64-qnx //score/... //tests/integration/...
```

`//score/...` contains the unit tests, `//tests/integration/...` the integration tests.
The unit and integration tests do not have to run together. Each path can also be tested on its own.

**Linux**

```sh
bazel build --config=x86_64-linux //score/...
bazel build --config=arm64-linux //score/...
```

Unit and integration tests, with the integration tests in a Docker container:

```sh
bazel test --config=x86_64-linux //score/... //tests/integration/...
```

With `--config=host`, the integration tests run directly on the host, see [Debugging](tests/integration/README.md#debugging).

### Integration tests

Every `integration_test` creates two test targets:
`<name>` for the Linux configs and `host`, and `<name>_qemu` for the QNX configs.
A `...` pattern runs only the targets of the selected config.
The `_qemu` targets are tagged `exclusive`, because QEMU uses a fixed port.
QEMU uses KVM if `/dev/kvm` is available.

To run one test target, or only the tests that match a pytest `-k` expression:

```sh
bazel test --config=x86_64-linux //tests/integration/health_monitor:hm_feature --test_arg=-k --test_arg=deadline
bazel test --config=x86_64-qnx //tests/integration/health_monitor:hm_feature_qemu --test_arg=-k --test_arg=deadline
```

The output and the results of a test target are in `bazel-testlogs/<package>/<target>/test.log` and `test.xml`.
More options are listed in [Test Options](tests/README.md#test-options), and the integration tests are described in [tests/integration/README.md](tests/integration/README.md).

### Quality

* For generating a code coverage report, see [quality/coverage/README.md](quality/coverage/README.md).
* For running tests with sanitizers enabled, see [quality/sanitizer/README.md](quality/sanitizer/README.md).

### Demo

See instructions [here](examples/README.md) on how to execute a demo scenario.

## Repository Structure

```
score_lifecycle/
├── score/                 # Lifecycle implementation
│   ├── launch_manager/    # Launch Manager daemon + library implementation + unit/component tests
│   └── health_monitor/    # Health Monitoring library implementation + unit/component tests
├── external/              # Third party software
├── examples/              # Example applications
├── scripts/               # Launch Manager Configuration generation
├── quality/               # Quality specific infrastructure code (e.g. code coverage)
└── tests/                 # Feature Integration tests
```

## Contributing

We welcome contributions! See our [Contributing Guide](CONTRIBUTION.md) for details.

## Support

### Community
- **Issues**: Report bugs and request features via [GitHub Issues](https://github.com/eclipse-score/lifecycle/issues)
- **Discussions**: Join lifecycle [slack channel](https://sdvworkinggroup.slack.com/archives/C094Z3BN1K4)

---
