..
   # *******************************************************************************
   # Copyright (c) 2026 Contributors to the Eclipse Foundation
   #
   # See the NOTICE file(s) distributed with this work for additional
   # information regarding copyright ownership.
   #
   # This program and the accompanying materials are made available under the
   # terms of the Apache License Version 2.0 which is available at
   # https://www.apache.org/licenses/LICENSE-2.0
   #
   # SPDX-License-Identifier: Apache-2.0
   # *******************************************************************************

.. document:: lifecycle Release Note v0.12.1
   :id: doc__lifecycle_release_note_v_0_12_1
   :status: valid
   :version: 1
   :safety: ASIL_B
   :security: NO
   :realizes: wp__module_sw_release_note[version==1]
   :tags:


Release Note v0.12.1
====================

Overview
--------

This document provides an overview of the changes, improvements, and bug fixes included in the software module release version named above
as compared to the module's origin release (which is usually the previous release).

Disclaimer
----------

This release note does not "release for production", as it does not come with a safety argumentation and a performed safety assessment.
The work products compiled in the safety package are created with care according to a process satisfying standards, but the as the project,
being a non-profit and open source organization, can not take over any liability for its content.

Changes to the Module
---------------------

New Features
~~~~~~~~~~~~

- None

Improvements
~~~~~~~~~~~~

- Implements the recovery escalation: Failure to transition to `fallback_run_target` or a component failure while in `fallback_run_target` will be treated as a critical failure and fire the watchdog.
  If no custom watchdog is provided, the default implementation will make Launch Manager process abort.
- The Rust health monitor API follows the C++ API (see `PR #1336 <https://github.com/eclipse-score/lifecycle/pull/1336>`_).
  See upgrade instructions below.

Bug Fixes
~~~~~~~~~

- Introduces proper handling of shared memory overflow for Launch Manager Alive Supervision (see `PR #1185 <https://github.com/eclipse-score/lifecycle/pull/1185>`_).
  The component can now recover from this failure with a restart. Previously, this permanently failed the alive supervision.
- The C++ health monitor worker keeps a fixed cycle grid (see `PR #1337 <https://github.com/eclipse-score/lifecycle/pull/1337>`_).
  A late wake does not delay the next cycles or cause a burst of catch-up cycles.

Other Changes by Label
~~~~~~~~~~~~~~~~~~~~~~

- QNX builds use QNX SDP 8.0.5 (see `PR #1327 <https://github.com/eclipse-score/lifecycle/pull/1327>`_).
  The SDP download needs a GitHub token, which the README describes.
- The examples QEMU test waits up to 10 s for the control daemon (see `PR #1339 <https://github.com/eclipse-score/lifecycle/pull/1339>`_).

Compatibility
~~~~~~~~~~~~~

- The following platforms are supported using the `bazel_cpp_toolchains <https://github.com/eclipse-score/bazel_cpp_toolchains>`_:

  - `x86_64-unknown-linux-gnu`
  - `aarch64-unknown-linux-gnu`
  - `x86_64-unknown-nto-qnx800`
  - `aarch64-unknown-nto-qnx800`

Performed Verification
~~~~~~~~~~~~~~~~~~~~~~

- Build on all supported platforms
- Unit test execution on all supported platforms

Known Issues
~~~~~~~~~~~~

- None

Known Vulnerabilities
~~~~~~~~~~~~~~~~~~~~~

- None

Upgrade Instructions
~~~~~~~~~~~~~~~~~~~~

- The Rust health monitor API has breaking changes in error codes, tags, getters and ``TimeRange``.
  The :ref:`hm_rust_api_migration` page maps the v0.12.0 Rust API to the new one.

*For any questions or support, please contact the* `Project Team <https://github.com/orgs/eclipse-score/projects/33>`_ *or raise an issue/discussion.*
