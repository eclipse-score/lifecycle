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

General
-------

* The Launch Manager offers its ``LmControlService`` over mw::com right before it starts the first State Manager.
  On qnx, ``pipe`` and ``fsevmgr`` must be running and a world-writable ``/tmp_discovery`` must be mounted by then.
  Afterwards, ``pipe`` and ``fsevmgr`` must not be stopped and ``/tmp_discovery`` must not be unmounted while the Launch Manager is running,
  because the ``mw::com`` runtime cannot be torn down and keeps its fds open.
* The ``LmControlService`` stays offered after the last State Manager stopped.

Component
---------

* The case where a process does not terminate in response to SIGKILL is not yet fully handled. See https://github.com/eclipse-score/lifecycle/issues/1079
  The intended behavior is subject to discussion.
* Components that start a process which daemonizes (qnx: procmgr_daemon(), linux: daemon()) are not fully supported.
  These components have to be configured as self-terminating and Launch Manager will consider them terminated after the daemonization.

Run Target
----------

* The ``recovery_action`` only supports ``switch_run_target`` with the
  ``run_target`` set to ``fallback_run_target``.

Recovery Actions
----------------

* The ``recovery_action`` ``switch_run_target`` only supports the ``run_target``
  set to ``fallback_run_target``. The proper recovery action to switch to a different run target is not yet implemented.
* There is no limit on the number of ``restart`` recovery actions over time. Each
  unexpected termination outside of a Run Target activation triggers a new recovery with
  the full ``activation_retry_attempts`` budget, so a component that reliably reaches
  the Ready State and then terminates is restarted indefinitely.

.. _lm_known_limitations_watchdog:

Watchdog
--------

* The default watchdog implementation is a placeholder that does not service any watchdog. A proper default implementation will be provided later.
* Not all required health checks are implemented. A serviced watchdog merely means that the main loop of the Launch Manager works.
* The minimum watchdog servicing interval is not yet configurable, but hardcoded in `score/launch_manager/src/daemon/src/common/constants.hpp` with constant `kMainLoopCycleTimeMs`.
