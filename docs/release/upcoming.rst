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

- None

Improvements
~~~~~~~~~~~~

- On QNX, the Launch Manager can now monitor processes that detach from it with ``procmgr_daemon()``.
  Such a daemon keeps its process ID, and the Launch Manager now handles it like any other process.
  For a daemon that exits, the Launch Manager observes the ``status`` passed to ``procmgr_daemon()``;
  for a daemon killed by a signal, it observes the signal (see "Daemonized Processes" in the integration guide).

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

- QNX components whose process calls ``procmgr_daemon()`` and keeps running no longer have to be configured
  as self-terminating. Configure them like any other long-running component:

  - Set ``is_self_terminating`` to ``false``.
  - Replace the ready condition ``"process_state": "Terminated"``, which is no longer reached at
    daemonization. Use ``"process_state": "Running"`` if the daemon is ready immediately or
    use a ``file_state`` ready condition on a file that the daemon creates once it is ready (e.g. ``/dev/random``).


*For any questions or support, please contact the* `Project Team <https://github.com/orgs/eclipse-score/projects/33>`_ *or raise an issue/discussion.*
