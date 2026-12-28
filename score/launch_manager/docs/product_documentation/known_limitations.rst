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

* The Launch Manager initializes mw::com on startup. Therefore on qnx the Launch Manager can currently only be started after fsevmgr is running and /tmp_discovery has been mounted.
  In the future we plan to overcome this limitation, so that Launch Manager can be the first process started on qnx.

Component
---------

* The case where a process does not terminate in response to SIGKILL is not yet fully handled. See https://github.com/eclipse-score/lifecycle/issues/1079
  The intended behavior is subject to discussion.
* Components that start a process which daemonizes (qnx: procmgr_daemon(), linux: daemon()) are not fully supported.
  These components have to use the ready condition ``process_exited``. The Launch Manager considers the component
  ready once the parent process has exited, and does not monitor or stop the daemonized process.
* A process that becomes ready and later terminates cleanly cannot be configured. With every ready condition except
  ``process_exited``, a termination of the process is a failure, even with exit status 0.
* ``file_state`` waits for a single path only. A process that creates several paths needs one component without a
  process per additional path.
* The process of a component with ``alive_supervision.enabled: false`` cannot create a
  ``score::mw::lifecycle::Alive`` instance: the Launch Manager only provides the alive interface
  (``LCM_ALIVE_INTERFACE_PATH``) to supervised processes, and the ``Alive`` constructor throws without it.
  This does not apply if only the global switch ``launch_manager.alive_supervision.enabled: false`` turns the
  supervision off.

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
