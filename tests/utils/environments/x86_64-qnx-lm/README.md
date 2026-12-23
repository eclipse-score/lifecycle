<!-- ----------------------------------------------------------------------------
  Copyright (c) 2026 Contributors to the Eclipse Foundation

  See the NOTICE file(s) distributed with this work for additional
  information regarding copyright ownership.

  This program and the accompanying materials are made available under the
  terms of the Apache License Version 2.0 which is available at
  https://www.apache.org/licenses/LICENSE-2.0

  SPDX-License-Identifier: Apache-2.0
----------------------------------------------------------------------------- -->

# QNX x86_64 QEMU image with the Launch Manager as first process

In this image, the startup script starts only the services that mw::com needs.
After that it starts the Launch Manager. The Launch Manager starts all other
services with [launch_manager_config.json](launch_manager_config.json).

## Build and start

```sh
bazel build --config=x86_64-qnx //tests/utils/environments/x86_64-qnx-lm:qemu_image

qemu-system-x86_64 -accel kvm -smp 2 -m 1G -cpu host -nographic -serial mon:stdio \
  -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0 \
  -netdev user,id=n1,hostfwd=tcp:127.0.0.1:2222-:22 -device virtio-net-pci,netdev=n1 \
  -kernel bazel-bin/tests/utils/environments/x86_64-qnx-lm/qemu_image.ifs
```

- The serial console is attached to your terminal. When the `# ` prompt
  appears, the shell is ready. The Launch Manager starts this shell as the
  `console` component, with `/dev/ser1` as its `sandbox.terminal`, so
  `/dev/ser1` is the shell's controlling terminal. Ctrl-C and Ctrl-Z work,
  because `devc-ser8250` runs in edited mode (`-e`). The Launch Manager also
  logs to `/dev/ser1`, so its log can hide the prompt: press Enter to see it again.
  Exiting the shell (`exit` or Ctrl-D), or a crash, makes the Launch Manager
  restart it, so a new `# ` prompt appears.
- To quit QEMU, press `Ctrl-A`, then `x`.
- To connect over SSH, run `ssh -p 2222 root@127.0.0.1` (no password).
- If `/dev/kvm` is not available, replace `-accel kvm -cpu host` with
  `-accel tcg -cpu max`. QEMU then emulates the CPU, which is much slower.

The Launch Manager logs to the console. The image booted successfully when the
log contains this line:

```
Completed the request for Run Target Startup in ... ms
```

## Automated test

[tests/integration/qnx_lm_startup](../../../integration/qnx_lm_startup) boots this
image and checks over SSH that the services of the Startup Run Target are running:

```sh
bazel test --config=x86_64-qnx //tests/integration/qnx_lm_startup
```
