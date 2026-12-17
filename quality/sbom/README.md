<!-- ----------------------------------------------------------------------------
  Copyright (c) 2026 Contributors to the Eclipse Foundation

  See the NOTICE file(s) distributed with this work for additional
  information regarding copyright ownership.

  This program and the accompanying materials are made available under the
  terms of the Apache License Version 2.0 which is available at
  https://www.apache.org/licenses/LICENSE-2.0

  SPDX-License-Identifier: Apache-2.0
----------------------------------------------------------------------------- -->

# Software Bill of Materials (SBOM)

[score_sbom](https://github.com/eclipse-score/sbom-tool) generates the SBOM of Lifecycle in
SPDX 2.3 and CycloneDX 1.6. It lists the external dependencies of the Launch Manager, the C++ and
Rust lifecycle client libraries and the C++ and Rust health monitoring libraries in the Linux
x86_64 build.

## Usage

```bash
bazel build --config=x86_64-linux //:sbom_product
```

The files are written to `bazel-bin/quality/sbom/sbom_product.spdx.json` and
`bazel-bin/quality/sbom/sbom_product.cdx.json`. score_sbom is a dev dependency, so the target is
only available when Lifecycle is the root module.

CI generates the SBOM for every pull request (`sbom` job in `.github/workflows/on-pr.yml`), and
the release workflow (`.github/workflows/release.yml`) attaches both files to the release.

The generation needs network access: it verifies the registry metadata of the modules in
`MODULE.bazel.lock` and reads the crate metadata from crates.io.

## Configuration

- `targets` in [BUILD](BUILD) lists the top-level product targets: the public aliases in
  `score/launch_manager/BUILD` and `score/health_monitor/BUILD` that no other product target
  depends on. The other public libraries are reached as their dependencies. Add a new top-level
  product target here.
- The module versions are read from `MODULE.bazel.lock`. score_sbom also records `MODULE.bazel`
  in the lockfile, so update the lockfile after every change to `MODULE.bazel`:
  `bazel mod deps --lockfile_mode=update`.

## Known limitations (score_sbom 0.1.2)

- The root component is `unversioned`: score_sbom takes the version only as a fixed string.
- The `acl` Debian package that score_baselibs downloads has no version and no package URL, and
  is listed with the license of score_baselibs.
