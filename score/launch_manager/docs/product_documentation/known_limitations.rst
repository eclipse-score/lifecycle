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

Known Limitations
*****************

Configuration
=============

Component
---------

* The ``activation_retry_delay_ms`` is currently not evaluated by the Launch Manager.
* The case where a process does not terminate in response to SIGKILL is not yet correctly handled. See https://github.com/eclipse-score/lifecycle/issues/1079
* The ``recovery_action`` ``switch_run_target`` only supports the ``run_target``
  set to ``fallback_run_target``.
* There is no limit on the number of ``restart`` recovery actions over time. Each
  unexpected termination outside of a Run Target activation triggers a new recovery with
  the full ``activation_attempts`` budget, so a component that reliably reaches
  the Ready State and then terminates is restarted indefinitely.

Run Target
----------

* The ``recovery_action`` only supports ``switch_run_target`` with the
  ``run_target`` set to ``fallback_run_target``.


.. _lm_known_limitations_watchdog:

Watchdog
--------

* The default watchdog implementation is a placeholder that does not service any watchdog. A proper default implementation will be provided later.
* Not all required health checks are implemented. A serviced watchdog merely means that the main loop of the Launch Manager works.
* The minimum watchdog servicing interval is not yet configurable, but hardcoded in `score/launch_manager/src/daemon/src/common/constants.hpp` with constant `kMainLoopCycleTimeMs`.
