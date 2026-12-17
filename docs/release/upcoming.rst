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

- The State Manager can request a regular shutdown of the Launch Manager with the new method
  ``ILmControl::lm_shutdown()``. The shutdown is the same as on ``SIGTERM``.
- The State Manager can request a fast shutdown of the Launch Manager with the new method
  ``ILmControl::lm_fast_shutdown()``. The Launch Manager then exits without stopping any component.

Improvements
~~~~~~~~~~~~

- The Launch Manager waits for ``SIGCHLD`` to collect terminated child processes, instead of blocking in ``wait()``.
  So it no longer polls while it has no child process, and it can exit while child processes are still running.
  ``SIGCHLD`` is blocked in all threads of the Launch Manager, like ``SIGTERM`` and ``SIGINT``.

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

- The ``LmControlService`` has the new method ``Shutdown``. Add it to the ``mw::com`` configuration of the Launch
  Manager and of the State Manager: with a ``methodId`` in the service type and with a ``queueSize`` in both service
  instances, as in the example configuration (see :ref:`lm_integration`). Without it, the Launch Manager terminates
  when it offers the service, and the State Manager when it connects to the Launch Manager.
- Classes that implement or mock ``ILmControl`` must implement the new method ``lm_shutdown()``.
- The ``LmControlService`` has the new method ``FastShutdown`` as well. Add it to the ``mw::com`` configuration like
  ``Shutdown``, with its own ``methodId``.
- Classes that implement or mock ``ILmControl`` must implement the new method ``lm_fast_shutdown()``.

*For any questions or support, please contact the* `Project Team <https://github.com/orgs/eclipse-score/projects/33>`_ *or raise an issue/discussion.*
