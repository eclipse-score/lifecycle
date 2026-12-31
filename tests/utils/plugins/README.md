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

# Fixtures shared by test modules

A test target does not need its own plugin for fixtures that several test modules share or that live for the whole session.
Put them into a `conftest.py` next to the test modules and pass it in `data` of `integration_test`; pytest loads it for the test modules of that directory.
Put classes and constants that the test modules import into a separate module in `deps`, since test modules must not import `conftest.py`.
Register such modules with `pytest.register_assert_rewrite` in `conftest.py` before importing them, so that pytest explains their failed asserts.
`integration_plugin` already registers `launch_manager`, `setup_test` and `target_utils` from `tests/utils/testing_utils` for every integration test.
`tests/integration/health_monitor` does this:

```starlark
py_library(
    name = "hm_helpers",
    srcs = ["hm_helpers.py"],
    deps = ["//tests/utils/testing_utils"],
)

integration_test(
    name = "hm_feature",
    args = ["--keep-target"],
    ...
    data = ["conftest.py"],
    deps = [":hm_helpers"],
)
```

- `args` are added to the pytest arguments of every run of the test.
  `--keep-target` makes the ITF `target` fixture session-scoped, so one container or QEMU VM serves all tests of the target.
- `integration_test` adds `integration_plugin` from this directory and the plugin of the target type (Docker, QEMU or `localhost_plugin`) itself.

A session-scoped fixture deploys the test binaries once with `deploy_test_binaries` from `tests/utils/testing_utils/setup_test.py`.
Test modules that use it must not import the autouse fixture `setup_test`, which deploys them before every test.
