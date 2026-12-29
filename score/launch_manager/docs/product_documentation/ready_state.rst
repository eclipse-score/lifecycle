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
State**. A component configures exactly one ready condition in
``component_properties.ready_condition``. Ready conditions are never combined.

A process that terminates on its own is a failure with every ready condition
except :ref:`lm_ready_condition_process_exited`, before and after the
component is ready and whatever its exit status. The configured recovery
action applies.

All ready conditions except :ref:`lm_ready_condition_process_exited` accept
the optional field ``clean_exit_allowed``. With ``true``, an exit with status 0
after the component became ready is not a failure, for example for a process
that reports ``kRunning`` early and finishes its work later:

.. code-block:: json

   {
      "running_reported": { "clean_exit_allowed": true }
   }

Before the component is ready, any termination stays a failure, and so does
any exit with a status other than 0. After the clean exit the component stays
ready, its dependents keep running and its alive supervision ends.

The following ready conditions are supported:

.. _lm_ready_condition_process_started:

Process Started
===============

**Configuration:**

.. code-block:: json

   {
      "process_started": {}
   }

The component is considered ready as soon as its process has been spawned
successfully.

Use this condition for daemons which do not use the lifecycle API.

.. _lm_ready_condition_running:

Running Reported
================

**Configuration:**

.. code-block:: json

   {
      "running_reported": {}
   }

The component is considered ready as soon as its process has reported
``kRunning`` to the **Launch Manager** via the lifecycle API. The process is
expected to remain alive and continue providing its service.

Use this condition for long-running daemons that signal readiness once their
initialization is complete. This is the default ready condition of a component
with a process, and the only one with which the component can be alive
supervised.

.. _lm_ready_condition_process_exited:

Process Exited
==============

**Configuration:**

.. code-block:: json

   {
      "process_exited": {}
   }

The component is considered ready once its process has exited with status 0.
Any other termination is a failure. The process does not need to report
``kRunning``.

Use this condition for one-shot tasks (e.g. mounting a filesystem, applying
configuration) that signal completion by exiting cleanly. It also fits a
process that daemonizes by forking: the component is ready once the parent
process has exited.

.. _lm_ready_condition_filestate:

File State
==========

**Configuration:**

.. code-block:: json

   {
      "file_state": {
         "state": "Exists",
         "polling_interval_ms": 10,
         "file_path": "/var/run/b/ready"
      }
   }

.. code-block:: json

   {
      "file_state": {
         "state": "NotExisting",
         "polling_interval_ms": 10,
         "file_path": "/var/run/c/startup.lock"
      }
   }

The component is considered ready once the file specified in ``file_path``
reaches the desired state (``Exists`` or ``NotExisting``). The **Launch
Manager** does not wait for ``kRunning`` first.

The Launch Manager polls for the existence or deletion of the file with the
configured ``polling_interval_ms``.

A component without a process can use this condition as well, for example to
wait for a resource which is provided outside of the **Launch Manager**. Then
the polling starts once all its dependencies are ready.

.. _lm_ready_condition_delay:

Delay
=====

**Configuration:**

.. code-block:: json

   {
      "delay": {
         "delay_ms": 500
      }
   }

The component is considered ready once the configured ``delay_ms`` has expired
after its process has been started, or after its dependencies are ready for a
component without a process. The **Launch Manager** does not wait for
``kRunning`` first.

``delay_ms`` must be less than ``ready_timeout_ms``, since the ready timeout is
measured from process creation and includes the delay.

Use this condition only for components which have no observable ready state,
i.e. which neither report ``kRunning`` nor create a file that could be waited
for.
