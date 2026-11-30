<!-- ----------------------------------------------------------------------------
  Copyright (c) 2026 Contributors to the Eclipse Foundation

  See the NOTICE file(s) distributed with this work for additional
  information regarding copyright ownership.

  This program and the accompanying materials are made available under the
  terms of the Apache License Version 2.0 which is available at
  https://www.apache.org/licenses/LICENSE-2.0

  SPDX-License-Identifier: Apache-2.0
----------------------------------------------------------------------------- -->

# Test Options

## Bazel Args

| Arg                            | What It Does                                                                |
|:-------------------------------|:-----------------------------------------------------------------------------|
|`--config=x86_64-linux`         | Runs the integration tests in a Docker container (targets `<name>`)          |
|`--config=x86_64-qnx`           | Runs the integration tests on QNX 8 in QEMU (targets `<name>_qemu`)          |
|`--sandbox_add_mount_pair=/tmp` | Uses the user's real `/tmp` dir for testing (only for `--config=host` builds)|
|`--test_output=streamed`        | logs appear while running                                                   |
|`--test_output=all`             | outputs all logs after test                                                 |
|`--test_output=errors`          | outputs the logs of the failed tests only                                   |
|`--nocache_test_results`        | Reruns tests even if they have previously passed                            |
|`--runs_per_test=N`             | Reruns the tests N times                                                    |
|`--compilation_mode=dbg`        | Builds the binaries in debug mode (debug symbols & `NDEBUG` **not** defined)|


## Pytest Args

Note the arguments are written so that you can add them to the end of the bazel
test command.

| Arg                            | What It Does                                      | Example Command                                 |
|:-------------------------------|:--------------------------------------------------|:------------------------------------------------|
|`--test_arg=--no-local-cleanup` | Integration tests don't clean up after running    |`bazel test //... --test_arg=--no-local-cleanup` |
|`--test_arg="--test_runner=XYZ"`| Integration tests run with the given test runner  |`bazel test //... --test_arg="--test_runner=time"` |
|`--test_arg=-s`                 | More logging from the python test framework       |`bazel test //... --test_arg=-s`                 |
|`--test_arg=-k --test_arg=<expr>`| Runs only the test functions matching the pytest expression |`bazel test //tests/integration/health_monitor:hm_feature --config=x86_64-linux --test_arg=-k --test_arg=deadline` |
|`--test_arg=--keep-target`      | Uses one target (container or QEMU VM) for all tests of a test target instead of a new one per test; `hm_feature` always sets it. Only for test targets whose tests do not rely on a fresh target |`bazel test //tests/integration/lm_self_health_check --config=x86_64-linux --test_arg=--keep-target` |
