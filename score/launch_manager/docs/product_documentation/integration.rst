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

.. _lm_integration:

Integration
***********

Configuration
=============

The **Launch Manager** is currently configured with a single json file.
See :ref:`lm_config` and :ref:`lm_config_examples` for details about the **Launch Manager** configuration format.

.. _lm_integration_generating_flatbuffer_file:

Generating flatbuffer file
--------------------------

The json configuration has to be converted to a flatbuffer file before it can
be used by the **Launch Manager**.

The provided bazel function ``launch_manager_config`` handles the compilation
of the json configuration to flatbuffer files.

.. code-block:: python

   load("@score_lifecycle//:defs.bzl", "launch_manager_config")

   # This is your launch manager json configuration
   exports_files(["lm_config.json"])

   # Afterwards, you can refer to the generated flatbuffer files with :example_config_gen
   # The generated flatbuffer file has identical as the json configuration file, but with ".bin" file ending (example: "lm_config.bin")
   launch_manager_config(
       name ="example_config_gen",
       config="//scripts/config_mapping:lm_config.json"
   )

.. _lm_integration_location_of_configuration_file:

Location of the configuration file
----------------------------------

The **Launch Manager** can be started with a CLI flag defining the absolute or
relative path to the configuration file:

``launch_manager -c <config path>``

Example: ``launch_manager -c /opt/launch_manager/etc/lm_config.bin``

If ``-c`` is not specified, the **Launch Manager** will attempt to load the
configuration from the default path ``etc/launch_manager_config.bin``.

Watchdog
--------

The **Launch Manager** services the watchdog implementation once per main loop iteration.
The main loop iteration time is currently hardcoded, see :ref:`known limitations <lm_known_limitations_watchdog>` for details.
In case of a critical error detected by the **Launch Manager**, the **Launch Manager** process aborts.

The default watchdog implementation is currently a placeholder that does not service any watchdog.
A proper default implementation will be provided later.
The integrator can already provide a custom watchdog implementation (see below) to supervise the **Launch Manager**.


Custom implementation
^^^^^^^^^^^^^^^^^^^^^

To connect the **Launch Manager** to a watchdog (e.g. a hardware watchdog device), a custom implementation can be provided.

A custom implementation is a ``cc_library`` that implements the interface
``@score_lifecycle//score/launch_manager:watchdog_interface_cc``.
Select it with the label flag:

``--@score_lifecycle//config:watchdog_impl=//my/pkg:my_custom_watchdog``


State manager mw::com config
----------------------------

An example ``mw::com`` config is provided with the following target
``//score/launch_manager:example_com_config``.
This is a single config that includes both **Launch Manager** and the
**State Manager** instance definition so they can be used by both.


For more information about the ``mw::com`` configuration please refer
to their documentation and tutorial at documentation
https://eclipse-score.github.io/communication/v0.6.0/score/mw/com/doc/tutorial/chapter_2/README.html#separate-configuration-files-for-provider-and-consumer

LmControlService service type
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

.. dropdown:: LmControlService service type

   .. literalinclude:: examples/mw_com_config.json
      :language: json

Service types
"""""""""""""

* **serviceTypeName**

  ``.serviceTypes[].serviceTypeName: "/score/mw/lifecycle/LmControlService"`` - 
  This is the name of the **Launch Manager** service.

* **version**

  ``.serviceTypes[].version: { "major": 1, "minor": 0 }`` - 
  This is the version of the service interface.

* **binding**

  ``.serviceTypes[].bindings[].binding: "SHM"`` - 
  This is the communication mechanism.

  ``.serviceTypes[].bindings[].serviceId: 7101`` - 
  This is the numeric identifier of the service for this binding.
  Note this can be changed to any number, however, it has to be unique to any
  other service used by this application.

* **events**

  ``.serviceTypes[].bindings[].events[]`` - 
  Events offered by the service. Each event has a name and a numeric id.
  Note the ID can be changed to any number, however, it has to be unique to any
  other binding used by this application.

  .. code-block:: json

    {
      "eventName": "ActivationResult",
      "eventId": 1
    }

* **methods**

  ``.serviceTypes[].bindings[].methods[]`` - 
  Methods offered by the service. Each method has a name and a numeric id.
  Note the ID can be changed to any number, however, it has to be unique to any
  other binding used by this application.

  .. code-block:: json

    {
      "methodName": "ActivateRunTarget",
      "methodId": 2
    },
    {
      "methodName": "GetActiveRunTarget",
      "methodId": 3
    },
    {
      "methodName": "Shutdown",
      "methodId": 4
    },
    {
      "methodName": "FastShutdown",
      "methodId": 5
    }

Service instances
"""""""""""""""""

The ``serviceInstances`` array defines the concrete instances of a service type.
Two instances of ``LmControlService`` are required, one used by the
**Launch Manager** (``LaunchManager/StateManager/Instance``) and one used by the
**State Manager** (``StateManager/LaunchManager/Instance``).

* **instanceSpecifier**

  ``.serviceInstances[].instanceSpecifier: "LaunchManager/StateManager/Instance"`` - 
  This is the name an application uses to look up the instance.

* **serviceTypeName**

  ``.serviceInstances[].serviceTypeName: "/score/mw/lifecycle/LmControlService"`` - 
  This is the service type the instance is created from. It must match a
  ``serviceTypeName`` in ``serviceTypes``.

* **version**

  ``.serviceInstances[].version: { "major": 1, "minor": 0 }``  -
  This is the version of the service type and must match the one in ``serviceTypes``.

* **instances**

  ``.serviceInstances[].instances[].instanceId`` - 
  Numeric identifier of the instance.
  Note the ID can be changed to any number, however, it has to be unique to any
  other instance used by this application.

  ``.serviceInstances[].instances[].asil-level`` - 
  Safety integrity level of the instance, either ``QM`` or ``ASIL-B``.

  ``.serviceInstances[].instances[].binding`` - 
  Communication mechanism, shall be ``SHM``.

  ``.serviceInstances[].instances[].events[]`` - 
  Per-method settings, for each method ``methodName``.

  ``.serviceInstances[].instances[].events[].numberOfSampleSlots`` - 
  Number of sample slots allocated for the event.
  **This is only configured on the server instance** i.e.
  ``LaunchManager/StateManager/Instance``.

  ``.serviceInstances[].instances[].events[].maxSubscribers`` - 
  Maximum number of simultaneous subscribers.
  **This is only configured on the server instance** i.e.
  ``LaunchManager/StateManager/Instance``.

  ``.serviceInstances[].instances[].methods[]`` - 
  Per-method settings, for each method ``methodName``.

  ``.serviceInstances[].instances[].methods[].queueSize`` - 
  Number of calls that can be queued by ``mw::com`` for the method.
  The example configures 1 for ``ActivateRunTarget``, ``GetActiveRunTarget``,
  ``Shutdown`` and ``FastShutdown``.

  .. code-block:: json

    {
      "instanceId": 1,
      "asil-level": "QM",
      "binding": "SHM",
      "events": [
        {
          "eventName": "ActivationResult",
          "numberOfSampleSlots": 8,
          "maxSubscribers": 1
        }
      ],
      "methods": [
        {
          "methodName": "ActivateRunTarget",
          "queueSize": 1
        },
        {
          "methodName": "GetActiveRunTarget",
          "queueSize": 1
        },
        {
          "methodName": "Shutdown",
          "queueSize": 1
        },
        {
          "methodName": "FastShutdown",
          "queueSize": 1
        }
      ]
    }

* **global**

  ``.global.asil-level: "QM"``

  This is the default safety integrity level for the whole configuration.

  ``.global.applicationID: <id>`` -
  Numeric identifier of the application that uses this ``mw::com`` configuration.
  The property is optional. If it is not set, ``mw::com`` falls back to the UID
  of the process and logs a message.

  **Each State Manager must use a unique** ``applicationID``.
  See the `mw::com configuration tutorial <https://eclipse-score.github.io/communication/v0.6.0/score/mw/com/doc/tutorial/chapter_2/README.html#separate-configuration-files-for-provider-and-consumer>`_ for an explanation of this.

  .. code-block:: json

    "global": {
      "asil-level": "QM",
      "applicationID": 1000
    }

Implementation
==============

Starting a process
------------------

A reporting process must signal to the Launch Manager that it has
started successfully by calling the lifecycle API for the language it is
implemented in.

A ``ready_timeout_ms`` can be configured for each component.
If the process does not report ``Running`` within that timeout, the Launch
Manager terminates the process and registers an error.

Stopping a process
------------------

A process can be configured to terminate in 2 ways:

-  **Self-terminating** - The process terminates whenever it wants.
-  **Non-self-terminating** - The process remains alive until LCM requests the process to end using a ``SIGTERM`` signal.

For a process to support being terminated by LCM, it needs to respond to
a ``SIGTERM`` signal by ending ongoing tasks, freeing resources and
exiting.
Note that a **Self-terminating** process also receives the ``SIGTERM`` signal when LCM
decides to deactivate it.

If a process does not terminate after receiving a ``SIGTERM``, and a
``shutdown_timeout_ms`` is configured, then after the timeout is fired a
``SIGKILL`` is sent and the process is forcefully terminated.

Examples
--------

.. dropdown:: C Reporting Process

   .. literalinclude:: examples/c_reporting_process.c
      :language: c

.. dropdown:: C++ Reporting Process

   .. literalinclude:: examples/cpp_reporting_process.cpp
      :language: cpp

.. dropdown:: Rust Reporting Process

   .. literalinclude:: examples/rust_reporting_process.rs
      :language: rust


The **Lifecycle Interface** also offers the ``run_application`` API, which
removes the boilerplate from a reporting process.

It:
-  Handles the ``SIGTERM`` signal.
-  Structures the application into an initialization phase and a running phase.
-  Reports the ``Running`` state in the background once initialization is done.

.. dropdown:: C++ Lifecycle Application

   .. literalinclude:: examples/cpp_lifecycle_application.cpp
      :language: cpp


State management
----------------

A **State Manager** is an application that decides which run-targets shall be
active by communicating with the Launch Manager using the ``ILmControl``
interface.
The **State Manager** is itself a managed component.
Before calling ``activate_run_target``, it must report the Running state to the
Launch Manager via any of the **Lifecycle Interfaces**.
Otherwise, the Launch Manager does not consider the State
Manager ready, which can lead to errors.

Additionally, the State Manager component must have
``application_profile.application_type`` set to ``State_Manager``.

The **State Manager** can request a regular shutdown of the Launch Manager with
``lm_shutdown()`` instead of sending it a ``SIGTERM`` signal. The shutdown is the
same as on ``SIGTERM``: the Launch Manager cancels any queued or ongoing Run Target
activation, activates the ``Off`` Run Target, which stops all components, and then
exits with exit code 0.
``lm_shutdown()`` returns as soon as the Launch Manager has accepted the request.
The **State Manager** itself is stopped like every other component, so it must
handle the ``SIGTERM`` signal it receives afterwards.
A repeated request is accepted without further effect. Once the Launch Manager
has stopped serving requests, ``lm_shutdown()`` fails with ``kCommunicationError``.

With ``lm_fast_shutdown()``, the **State Manager** requests a fast shutdown
instead, for example when the system has to restart quickly. The Launch Manager
then exits with exit code 0 without stopping any component: it drops the queued
activations and cancels the ongoing activation or recovery, but it skips the
``Off`` Run Target. It sends neither ``SIGTERM`` nor ``SIGKILL``, also not to a
component whose activation it cancels. A component that the Launch Manager is
stopping at that moment, for example for a Run Target switch, may already have
received ``SIGTERM``: the Launch Manager no longer waits for its termination and
does not send ``SIGKILL``.
The **State Manager** and all other components keep running after the Launch
Manager has exited, and nobody supervises them any more. The **State Manager**,
or whoever requests the fast shutdown, is responsible for them, typically by
restarting the system right afterwards. The components can still call their
client libraries; a call that needs the Launch Manager fails instead of blocking.
Only the first shutdown request counts: after a fast shutdown, and after a
regular one, ``lm_fast_shutdown()`` is rejected with ``kShuttingDown``, and after
a fast shutdown ``lm_shutdown()`` is rejected as well. Once the Launch Manager has
exited, both fail with ``kCommunicationError``.

Example
^^^^^^^

.. dropdown:: State Manager example

   .. literalinclude:: examples/example_state_manager.cpp
      :language: cpp
