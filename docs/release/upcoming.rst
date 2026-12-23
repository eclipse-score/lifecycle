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
- The ``switch_run_target`` Run Target recovery action can switch to any configured Run Target.
  Previously it was only possible to switch to ``fallback_run_target``.
  When a component fails unexpectedly during the activation of a Run Target
  or while it is active and has no applicable component recovery action, the Launch Manager executes the
  recovery action of the requested Run Target. If the recovery fails, or if the recovery Run Target itself
  fails to activate, the Launch Manager escalates to the ``fallback_run_target``.
  (See issues https://github.com/eclipse-score/lifecycle/issues/1456 and https://github.com/eclipse-score/lifecycle/issues/1457)

Improvements
~~~~~~~~~~~~

- The settings of the Launch Manager itself are grouped in the new ``launch_manager`` section of the
  Launch Manager configuration: ``initial_run_target``, ``fallback_run_target`` and
  ``alive_evaluation_cycle_ms``, which replaces ``alive_supervision.evaluation_cycle_ms``.
  See upgrade instructions below.
- The config mapping script (``lifecycle_config.py``) now accepts any existing Run Target for a
  ``switch_run_target`` Run Target recovery action, and reports an error for an unknown one. Component
  recovery actions can still only switch to ``fallback_run_target``.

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
  ``alive_supervision.evaluation_cycle_ms`` (at the root level or in ``defaults``) with
  ``launch_manager.alive_evaluation_cycle_ms``.
- The integer values of the health monitor ``ErrorCode`` in C++ and Rust are one higher than in v0.12.1.
  Code that uses the enumerators needs only a rebuild.
  Code that uses the integer values needs a change.

*For any questions or support, please contact the* `Project Team <https://github.com/orgs/eclipse-score/projects/33>`_ *or raise an issue/discussion.*
