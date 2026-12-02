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

.. _lifecycle_design_decisions:

Design Decisions
################

In-Process Health Monitor
=========================

.. dec_rec:: In-Process Health Monitor
   :id: dec_rec__lifecycle__in_process_health_monitor
   :status: accepted
   :version: 1
   :context: Architecture
   :decision: The Health Monitor is realized as a library linked into the monitored application.
   :consequences: Inter process communication is only required for the alive monitoring towards the Launch Manager and the configuration becomes simpler, at the cost of a harder safety argumentation.
   :affects: doc__lifecycle_module_architecture

The :term:`Health Monitor` is realized as a library linked into the monitored
application rather than as a separate monitoring process. The motivation and
the resulting trade-offs are the following.

Context
-------

The :term:`Health Monitor` provides the application health monitoring functions
(checkpoint supervision, deadline supervision and logical supervision) in a
similar fashion as the AUTOSAR `Platform Health Manager` (PHM). These functions
can either be linked into the monitored application or be placed in a separate
monitoring process.

Consequences
------------

- Inter process communication (IPC) is only needed for the alive monitoring between :term:`Health Monitor` and :term:`Launch Manager`
- Easier configuration
    - The monitoring rules can be configured dynamically on demand
    - The monitoring can be started and stopped dynamically
- Debugging of problems possibly easier
    - Mapping of the events from a single process vs. the monitored application and the monitor

Alternatives Considered
-----------------------

Classical external process monitoring
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

In a classical external process monitoring, the application process only reports checkpoints via IPC to a separate monitoring daemon.
The monitoring daemon is configured with the supervisions that shall be checked on the reported checkpoints.

In this approach the safety argumentation is clear: The monitoring is completely done in a separate process.

Drawbacks of the selected solution over classical external process monitoring:

- Harder safety argumentation. The following chapter describes the issues and the possible solutions.

Justification for the decision
------------------------------

As the :term:`Health Monitor` is linked as part of the monitored application, it raises the following concerns
with respect to safety:

- How can it be ensured that the monitored application does not interfere with the monitoring functionality?
- How can it be ensured that the :term:`Health Monitor` does not incorrectly report alive to the :term:`Launch Manager` when it has detected
  a supervision error?


These concerns are valid, but can be addressed using the following techniques:

- Hiding of the internal data from the user:
    - For example, if the monitoring is implemented in a thread, the thread ID must not be exposed to the calling application.
    - Hide the implementation for example with the pImpl-approach
- Protecting the memory of the library by using guard pages where the application memory is located, and protecting it with mprotect()
   - possibly with the help of a custom allocator
- Protecting the data with a checksum and possibly a sequence counter
   - The internal data of the library can be checksum'ed every operation cycle, and by adding for example, a sequence
     counter (or some more complex mathematical function), further checkpoints for detecting misbehavior can be implemented
- Using a safe programming language, which does not allow a raw pointer access
- Testing the application with Valgrind etc.
- Redundant monitoring, if the self monitoring suggested before is not sufficient, a separate library can be implemented in a different memory location to detect sporadic corruption of the :term:`Health Monitor's <Health Monitor>` memory location.

Launch Manager starts processes on a thread pool
================================================

.. dec_rec:: Thread Pool for process starting and stopping
   :id: dec_rec__lifecycle__thread_pool_process
   :status: accepted
   :version: 1
   :context: Architecture
   :decision: The Launch Manager uses a configurable thread pool to start and stop processes concurrently
   :consequences: Process lifecycle operations are organized around a configurable thread pool
   :affects: comp__lifecycle_launch_manager

The Launch Manager uses a configurable thread pool to start and stop processes concurrently.
Projects can adjust the pool size to meet their needs and reduce startup time.

Context
-------

The Launch Manager is responsible for starting and stopping system processes.
Large systems may require many processes to be started or stopped, with multiple operations able to run concurrently.
Fast startup is an important performance goal for the Launch Manager.

Consequences
------------

The Launch Manager's process lifecycle operations are organized around a configurable thread pool, whose size can be adapted to project requirements.

Launch Manager Alive Monitoring is polling-based
================================================

.. dec_rec:: Launch Manager Alive Monitoring is polling-based
   :id: dec_rec__lifecycle__lm_alive_polling
   :status: accepted
   :version: 1
   :context: Architecture
   :decision: The Launch Manager evaluates alive notifications periodically rather than as they arrive
   :consequences: Reduced CPU load, with failure detection delayed by up to one polling cycle
   :affects: comp__lifecycle_launch_manager

The Launch Manager polls IPC channels at a configurable interval, collecting alive notifications and evaluating alive supervisions.

Applications write notifications to an IPC buffer without waiting for the Launch Manager to process them.
This reduces the Launch Manager's CPU load compared with handling each notification as it arrives.

Context
-------

The Launch Manager supervises application processes by checking whether they send alive notifications at the expected frequency.
A system may have many application processes sending notifications at short intervals.

Consequences
------------

Because the Launch Manager evaluates notifications once per cycle instead of as they arrive, it uses less CPU to process them.
An alive supervision failure may therefore go undetected until the next polling cycle.
Configure the cycle time to balance the desired detection time against acceptable CPU load.


Flatbuffer configuration
========================

.. dec_rec:: Flatbuffer Configuration
   :id: dec_rec__lifecycle__flatbuffer_config
   :status: accepted
   :version: 1
   :context: Architecture
   :decision: The Launch Manager uses a binary configuration format to reduce startup time
   :consequences: Fast configuration loading
   :affects: comp__lifecycle_launch_manager

The Launch Manager uses FlatBuffers as its binary configuration format to reduce startup time.

Context
-------

At startup, the Launch Manager reads configuration files to determine which processes to start.
Loading this configuration is on the time-critical startup path.


Consequences
------------

The Launch Manager configuration must first be compiled into a binary format for the target.
Compared with a textual format such as JSON, the FlatBuffers binary configuration can be loaded faster, particularly for larger configuration files.


Kill process after supervision failure
======================================

.. dec_rec:: Kill process after supervision failure
   :id: dec_rec__lifecycle__kill_supervision_fail
   :status: accepted
   :version: 1
   :context: Architecture
   :decision: The Launch Manager terminates a process with SIGKILL when its alive supervision fails
   :consequences: A process that failed supervision stops immediately, without a chance to clean up
   :affects: comp__lifecycle_launch_manager

Context
-------

The Launch Manager can start processes with alive supervision.
A supervised process must send alive notifications at the configured frequency.
If it does not, its alive supervision fails and the Launch Manager initiates a recovery action.

Unlike a crashed process, a process that fails alive supervision is still running.
Its state is unknown: it may be hanging, stuck in a loop, or otherwise malfunctioning.
It keeps running until the Launch Manager terminates it.

Options Considered
------------------

Option A: Send SIGTERM, then SIGKILL after the shutdown timeout
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

Pros:

* Consistent with the regular shutdown of a process.
* The process can clean up before it exits.

Cons:

* In the worst case, the process keeps running in an unknown and possibly unsafe state for the full shutdown timeout before it is killed.
* A process that failed supervision may not be able to handle SIGTERM correctly, so the timeout is likely to expire anyway.

Option B: Send SIGKILL immediately
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

Pros:

* The process stops as soon as the supervision failure is detected and cannot continue running in an unsafe state.
* Recovery can start without waiting for the shutdown timeout.

Cons:

* The process cannot clean up, for example by persisting data or closing communication channels.

Decision
--------

Option B: Send SIGKILL immediately.

A process that failed supervision cannot be trusted to shut down correctly.
Stopping it immediately is safer than letting it run for the duration of the shutdown timeout.

Consequences
------------

The Launch Manager kills a process as soon as it detects a supervision failure.
Applications must not rely on a graceful shutdown after a supervision failure.
Data that has to survive such a failure must be persisted during normal operation.


Launch Manager uses posix_spawn() to start processes on QNX
===========================================================

.. dec_rec:: posix_spawn on QNX
   :id: dec_rec__lifecycle__posix_spawn
   :status: accepted
   :version: 1
   :context: Architecture
   :decision: The Launch Manager uses posix_spawn() to start processes on QNX
   :consequences: Faster process starts on QNX, separate QNX and Linux implementations behind a common OSAL interface
   :affects: comp__lifecycle_launch_manager

Context
-------

The Launch Manager starts the processes of the system, which may include all processes during the startup of the machine.
The time needed to start a process directly adds to the startup time, so starting processes has to be efficient.

Before a new process executes its first instruction, the Launch Manager has to apply the configured attributes,
e.g. user and group IDs, supplementary groups, scheduling policy and priority, CPU affinity, resource limits,
working directory and process group.

At the time of the decision the Launch Manager uses fork()+execve() for both Linux and QNX for process start.

Options Considered
------------------

Option A: Continue using fork() + execve() on QNX and Linux
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

Pros:

* One implementation for both platforms
* fork() is cheap on Linux due to copy-on-write
* All attributes can be applied in the child process between fork() and execve()

Cons:

* fork() is considerably slower than posix_spawn() on QNX
* The code between fork() and execve() must only call async-signal-safe functions, which is difficult to guarantee

Option B: Use posix_spawn() on QNX and Linux
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

Pros:

* posix_spawn() is considerably faster than fork() on QNX
* No code runs in the child process between process creation and execution of the new program

Cons:

* The POSIX standard posix_spawn() cannot set most of the required attributes, e.g. user and group IDs,
  supplementary groups, CPU affinity and resource limits.
  QNX closes this gap with platform-specific extensions, Linux does not.
* Linux provides no way to start the process held, so the missing attributes cannot be applied afterwards
  before the new program runs.
  On Linux, a helper process would be required that sets the missing attributes before the new program runs.

Option C: Use posix_spawn() on QNX and fork() + execve() on Linux
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

Pros:

* Fast process starts on QNX using posix_spawn() and its QNX-specific extensions
* Fast process starts on Linux using fork() + execve()
* All required attributes can be applied on both platforms

Cons:

* Two implementations to maintain, one for QNX and one for Linux
* On Linux, the code between fork() and execve() must only call async-signal-safe functions,
  which is difficult to guarantee

Evaluation
----------

Option A is ruled out, because the performance penalty of fork() on QNX is too high.

Option B is ruled out, because posix_spawn() on Linux cannot apply the required process attributes.

Option C provides the best performance on both platforms and supports all required attributes.

Decision
--------

Option C: The Launch Manager uses posix_spawn() to start processes on QNX-only.
We accept the platform-specific implementations in exchange for the best performance on both platforms.

Different alterantives for Linux other than fork()+execve() have not been evaluated here.

See :ref:`lm_fork_vs_posix_spawn` for a detailed comparison of the observable differences
between fork() + execve() and posix_spawn() on QNX.

Consequences
------------

Processes are started differently on QNX and Linux.
The difference is hidden behind a common interface in the OSAL layer of the Launch Manager,
so the rest of the Launch Manager is not affected.




Forced activation can override ongoing recovery
===============================================

.. dec_rec:: Forced activation can override ongoing recovery
   :id: dec_rec__lifecycle__forced_activation_can_override_recovery
   :status: accepted
   :version: 1
   :context: Architecture
   :decision: A forced Run Target activation requested by the State Manager can override any ongoing recovery
   :consequences: The State Manager stays in control of the Launch Manager at all times and can use a forced activation as a recovery method, at the cost of potentially interrupting a recovery that would have succeeded
   :affects: comp__lifecycle_launch_manager

A Run Target activation requested with ``force = true`` cancels any ongoing recovery
and starts immediately.

Context
-------

The Launch Manager can start a recovery action on its own, for example when a
reporting component fails to report running. A recovery action activates a Run
Target without a request from the State Manager.

A State Manager requests activations using ``activate_run_target(name, force)``.
A request with ``force = false`` is queued behind the in-progress activation.
A request with ``force = true`` cancels the in-progress activation, discards the
queued requests and starts immediately.
It had to be decided whether a forced activation also applies when the
in-progress activation is a recovery action.

Options Considered
------------------

Option A: A recovery action cannot be overridden
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

Pros:

* A recovery action always runs to completion.

Cons:

* The State Manager has no way to influence the Launch Manager while a recovery
  is ongoing.
* If the recovery does not lead to a usable state, the State Manager cannot
  intervene.

Option B: A forced activation overrides an ongoing recovery
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

Pros:

* The State Manager can control the Launch Manager at all times.
* The State Manager can use a forced activation as its own recovery method.

Cons:

* A recovery that would have succeeded may be interrupted by the State Manager.

Decision
--------

Option B: A forced activation overrides any ongoing recovery.

The State Manager is responsible for the state of the system and must be able to
control the behavior of the Launch Manager at all times, even while a recovery is
in progress.

Consequences
------------

A State Manager that requests a forced activation during a recovery cancels that
recovery and the requested Run Target is activated instead.
The activation callback then reports the activation with the source
``kStateManagerRequest``.
A State Manager can use this to implement its own recovery strategy.
A State Manager must be aware that a forced activation can interrupt a recovery
that would otherwise have succeeded.

This decision was discussed in https://github.com/orgs/eclipse-score/discussions/2386.
