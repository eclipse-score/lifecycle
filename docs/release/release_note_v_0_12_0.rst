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

.. document:: lifecycle Release Note v0.12.0
   :id: doc__lifecycle_release_note_v0_12_0
   :status: valid
   :version: 1
   :safety: ASIL_B
   :security: NO
   :realizes: wp__module_sw_release_note[version==1]
   :tags:


Release Note v0.12.0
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

- Component recovery action ``deployment_config.recovery_action.restart`` is now supported.
  If a component terminates unexpectedly after successful Run Target activation, only the affected component
  is restarted while the Run Target remains active. The restart uses the component's
  ``activation_attempts`` (and ``activation_retry_delay_ms``) settings. If the restart
  fails, the Launch Manager switches to the ``fallback_run_target``.
- Configuration option ``deployment_config.activation_retry_delay_ms`` is now evaluated.
  The Launch Manager waits the configured time before each activation retry of a component.
- Health Monitor is now available as pure C++ implementation. Previously, the C++ APIs were on top of a rust implementation. 
  See upgrade instructions below.
- A custom watchdog implementation can be integrated into Launch Manager using a bazel label (``--@score_lifecycle//config:watchdog_impl=//my/pkg:my_custom_watchdog``).
  The legacy watchdog implementation based on a /dev/watchdog device file has been removed.

Improvements
~~~~~~~~~~~~

- ``ILmControl::activate_run_target()`` takes an ``ActivationType`` instead of ``bool force``:
  ``ActivationType::Queued`` (default) or ``ActivationType::Forced``.
  The ``bool`` overload is deprecated and forwards to the new one: ``false`` maps to ``ActivationType::Queued``
  and ``true`` to ``ActivationType::Forced``. Classes that implement or mock ``ILmControl`` must change their
  override of ``activate_run_target()`` to take ``ActivationType``.
- Configuration option ``deployment_config.activation_retry_attempts`` is replaced by
  ``deployment_config.activation_attempts``, which specifies the total number of activation
  attempts including the first one (range 1 to 255, default 1).
- Fixes a bug where an overflow in the Launch Manager Alive supervision would permanently fail the supervision even after component restarts.

Bug Fixes
~~~~~~~~~

- None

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

- The Launch Manager configuration ``schema_version`` is increased from ``2`` to ``3`` because of the
  breaking configuration changes listed below. Set ``"schema_version": 3`` in all Launch Manager
  configuration files. The Launch Manager rejects configurations with any other ``schema_version``.
- The ``restart`` recovery action no longer accepts the parameters ``number_of_attempts`` and
  ``delay_before_restart_ms``; it must be configured as an empty object (``"restart": {}``).
  Configure ``deployment_config.activation_attempts`` and
  ``deployment_config.activation_retry_delay_ms`` instead.
- Configuration option ``deployment_config.activation_retry_attempts`` is removed. Replace it with
  ``deployment_config.activation_attempts`` set to ``activation_retry_attempts + 1``
  (e.g. ``"activation_retry_attempts": 0`` becomes ``"activation_attempts": 1``).
- The C++ health monitor API moves from ``score::mw::health`` to ``score::health_monitor``.
  The :ref:`hm_cpp_api_migration` page maps the old API to the new one.

*For any questions or support, please contact the* `Project Team <https://github.com/orgs/eclipse-score/projects/33>`_ *or raise an issue/discussion.*
