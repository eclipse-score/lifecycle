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

.. document:: lifecycle Release Note v0.0.0
   :id: doc__lifecycle_release_note_v0_0_0
   :status: valid
   :version: 1
   :safety: ASIL_B
   :security: NO
   :realizes: wp__module_sw_release_note[version==1]
   :tags:


UPCOMING
========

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

- The number of worker threads of the Launch Manager, which start and stop components in parallel, is
  configurable with ``launch_manager.worker_threads`` (4 to 64, default 16).
- The alive supervision of all components can be turned off with the global switch
  ``launch_manager.alive_supervision.enabled`` (default ``true``), whatever the components configure.
  With the switch off, the ``score::mw::lifecycle::Alive`` instances of components that enable their supervision log
  a warning and ignore the alive notifications, so these processes need no change.
- A ready condition can allow a clean exit after Ready with ``clean_exit_allowed: true``, e.g.
  ``"running_reported": { "clean_exit_allowed": true }``: an exit with status 0 after the component became ready is
  not a failure. Available for all ready conditions except ``process_exited``.

Improvements
~~~~~~~~~~~~

- The settings of the Launch Manager itself are grouped in the new ``launch_manager`` section of the
  Launch Manager configuration: ``initial_run_target``, ``fallback_run_target`` and
  ``alive_supervision`` with ``enabled`` and ``evaluation_cycle_ms``.
  See upgrade instructions below.
- The health monitor can return an error for a time range that is not valid, instead of aborting.
  C++ has the new ``TimeRange::Create()``, and Rust has the new ``TimeRange::from_range()``.
  The C++ constructor ``TimeRange(min, max)`` and Rust ``TimeRange::new()`` still abort or panic, and are deprecated
  (see `PR #1376 <https://github.com/eclipse-score/lifecycle/pull/1376>`_).

Bug Fixes
~~~~~~~~~

- The config mapping script (`lifecycle_config.py`) no longer crashes when given a `component` without `component_properies`
  (see `PR #1397 <https://github.com/eclipse-score/lifecycle/pull/1397>`_).

Other Changes by Label
~~~~~~~~~~~~~~~~~~~~~~

- None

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

- The Launch Manager configuration ``schema_version`` is increased from ``3`` to ``4``. Set
  ``"schema_version": 4`` in all Launch Manager configuration files. The Launch Manager rejects
  configurations with any other ``schema_version``.
- The settings of the Launch Manager itself move into the new ``launch_manager`` section:
  move ``initial_run_target`` and ``fallback_run_target`` into ``launch_manager``, and replace
  ``alive_supervision`` (at the root level or in ``defaults``) into ``launch_manager``:
  ``launch_manager.alive_supervision.evaluation_cycle_ms``.
- Replace ``is_self_terminating: true`` of a component which becomes ready before its process exits by
  ``clean_exit_allowed: true`` in its ready condition. Unlike ``is_self_terminating``, it does not allow an exit
  before the component is ready.
- The integer values of the health monitor ``ErrorCode`` in C++ and Rust are one higher than in v0.12.1.
  Code that uses the enumerators needs only a rebuild.
  Code that uses the integer values needs a change.
- Breaking change: Rust ``TimeRange::from_interval()`` returns ``Result<TimeRange, ErrorCode>`` instead of ``TimeRange``.
  Code that uses the old return type does not compile until it handles the error.
- Replace the deprecated C++ constructor ``TimeRange(min, max)`` with ``TimeRange::Create()``, and the deprecated Rust
  ``TimeRange::new()`` with ``TimeRange::from_range()``.

*For any questions or support, please contact the* `Project Team <https://github.com/orgs/eclipse-score/projects/33>`_ *or raise an issue/discussion.*
