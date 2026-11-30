<!-- ----------------------------------------------------------------------------
  Copyright (c) 2026 Contributors to the Eclipse Foundation

  See the NOTICE file(s) distributed with this work for additional
  information regarding copyright ownership.

  This program and the accompanying materials are made available under the
  terms of the Apache License Version 2.0 which is available at
  https://www.apache.org/licenses/LICENSE-2.0

  SPDX-License-Identifier: Apache-2.0
----------------------------------------------------------------------------- -->

# LocalTarget

An ITF plugin to allow for testing locally.
This implements the `itf.core.target.Target` & `itf.core.process.AsyncProcess`.

This will deploy the files into the directory `/tmp` on your host machine.
So before running please create those directories with permissions so that your
user can write to those directories.
Note that bazel mounts the `/tmp` directory inside of the sandbox so you will
not see the files inside the `/tmp` directory unless you use `--sandbox_add_mount_pair=/tmp`.

# Test-specific plugins

A test can bring its own pytest plugin, for example for fixtures that several test
modules share or that live for the whole test session.
Put the plugin module into a `py_library`, wrap it in a `py_itf_plugin` and pass that
to `plugins` of `integration_test`, as `tests/integration/health_monitor/BUILD` does:

```starlark
load("@rules_python//python:defs.bzl", "py_library")
load("@score_itf//bazel:py_itf_plugin.bzl", "py_itf_plugin")
load("//tests/utils/bazel:integration.bzl", "integration_test")

py_library(
    name = "hm_fixtures",
    srcs = ["hm_fixtures.py"],
    deps = ["//tests/utils/testing_utils"],
)

py_itf_plugin(
    name = "hm_plugin",
    enabled_plugins = ["tests.integration.health_monitor.hm_fixtures"],
    plugin_args = ["--keep-target"],
    py_library = ":hm_fixtures",
)

integration_test(
    name = "hm_feature",
    ...
    plugins = [":hm_plugin"],
)
```

- `enabled_plugins` lists the modules that pytest loads with `-p <module>`.
- `plugin_args` are added to the pytest arguments of every run of the test.
  `--keep-target` makes the ITF `target` fixture session-scoped, so one container or
  QEMU VM serves all tests of the target.
- `integration_test` adds `integration_plugin` from this directory and the plugin of
  the target type (Docker, QEMU or `localhost_plugin`) itself.

A session-scoped fixture deploys the test binaries once with `deploy_test_binaries`
from `tests/utils/testing_utils/setup_test.py`. Test modules that use it must not
import the autouse fixture `setup_test`, which deploys them before every test.
