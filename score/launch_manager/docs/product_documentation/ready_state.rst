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

.. _lm_ready_conditions:

Ready Conditions
****************

A **Ready Condition** defines what must be true of a component before the
**Launch Manager** considers that component to have reached its **Ready
State**.

The following ready conditions are supported:

.. _lm_ready_condition_running:

Process Running
===============

**Configuration:**

.. code-block:: json

   {
      "process_state":"Running"
   }

The component is considered ready as soon as its process has reported
``kRunning`` to the **Launch Manager** via the lifecycle API. The process is
expected to remain alive and continue providing its service.

Use this condition for long-running daemons that signal readiness once their
initialization is complete.

.. _lm_ready_condition_terminated:

Process Terminated
==================

**Configuration:**

.. code-block:: json

   {
      "process_state":"Terminated"
   }

The component is considered ready once its process has reported ``kRunning``
via the lifecycle API **and** subsequently terminated with a successful exit
code.
A process that exits without first reporting ``kRunning`` is treated as a
failure, not as reaching the Ready State.

Use this condition for one-shot tasks (e.g. mounting a filesystem, applying
configuration) that signal completion by exiting cleanly.


.. _lm_ready_condition_filestate:

File State
==========

**Configuration:**

.. code-block:: json

   {
      "file_state": {
         "state": "Exists",
         "polling_interval": 0.01,
         "file_path": "/var/run/b/ready"
      }
   }

.. code-block:: json

   {
      "file_state": {
         "state": "NotExisting",
         "polling_interval": 0.01,
         "file_path": "/var/run/c/startup.lock"
      }
   }

The component is considered ready once the file specified in ``file_path``
reaches the desired state (``Exists`` or ``NotExisting``).
For a component whose process reports via the lifecycle API (application types
``Reporting``, ``Reporting_And_Supervised`` and ``State_Manager``), the process
must first report ``kRunning``; only then is the file state waited for.
Both share the ``ready_timeout_ms``.

The Launch Manager polls for the existence or deletion of the file with the
configured ``polling_interval``.

.. _lm_ready_condition_delay:

Delay
=====

**Configuration:**

.. code-block:: json

   {
      "delay_ms": 500
   }

The component is considered ready once the configured ``delay_ms`` has expired
after its process has been started.
For a component whose process reports via the lifecycle API (application types
``Reporting``, ``Reporting_And_Supervised`` and ``State_Manager``), the process
must first report ``kRunning``; only then does the delay start.
If the process terminates during the delay, the component fails to become
ready, unless it is self-terminating and exits with status 0.

``delay_ms`` must be less than ``ready_timeout_ms``, since the ready timeout is
measured from process creation and includes the delay.

Use this condition only for components which have no observable ready state,
i.e. which neither report ``kRunning`` nor create a file that could be waited
for.
