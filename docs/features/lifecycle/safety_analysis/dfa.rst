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


DFA (Dependent Failure Analysis)
================================

.. document:: Lifecycle DFA
   :id: doc__lifecycle_dfa
   :status: draft
   :version: 1
   :safety: ASIL_B
   :security: NO
   :realizes: wp__feature_dfa[version==1]

.. note:: Use the content of the document to describe e.g. why a fault model is not applicable for the diagram.


The DFA for the feature Lifecycle is performed. To show evidence that all failure initiators are considered, the applicability has to be filled out in the
following tables. For all applicable failure initiators, the DFA has to be performed.

.. attention::
    **Draft:** the applicability assessment below is based on the feature architecture
    (:need:`doc__lifecycle_module_architecture`) and the Health Monitor FMEA (:need:`doc__health_monitor_fmea`).
    The ``feat_saf_dfa`` entries for the applicable rows follow once the feature AoU
    (:need:`doc__lifecycle_feat_aou`) are reviewed, because they are the ``mitigated_by`` targets.

The two elements below are the :need:`comp__health_monitor`, a library in the process of the monitored
application, and the :need:`comp__lifecycle_launch_manager`, a separate daemon process. They communicate only
via the Alive interface
(:need:`logic_arc_int__lifecycle__alive_if`, see :need:`feat_arc_dyn__lifecycle__app_health_mon`).

Dependent Failure Initiators
----------------------------

Shared resources
^^^^^^^^^^^^^^^^

The dependent failure initiators related to shared resources are not applicable for the features. The shared resources
will be considered in the platform DFA.

Communication between the two elements
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

Receiving function is affected by information that is false, lost, sent multiple times, or in the wrong order etc. from the sender.

.. list-table:: DFA communication between elements
  :header-rows: 1
  :widths: 10,20,10,20

  * - ID
    - Violation cause communication between elements
    - Applicability
    - Rationale
  * - CO_01_01
    - Information passed via argument through a function call, or via writing/reading a variable being global to the two software functions (data flow)
    - no
    - The two elements run in separate processes and share no variable or function call; their data
      exchange is the Alive interface, see CO_01_02.
  * - CO_01_02
    - Data or message corruption / repetition / loss / delay / masquerading or incorrect addressing of information
    - yes
    - Alive and failure notifications (``ReportAlive()``, ``ReportFailure()``, see
      :need:`feat_arc_dyn__lifecycle__app_health_mon`) are exchanged via shared memory. Known instances:
      pages mapped without read permission corrupted data on AArch64
      (`#499 <https://github.com/eclipse-score/lifecycle/issues/499>`_, fixed), and a client could take
      another file descriptor for the shared memory of the Launch Manager
      (`#830 <https://github.com/eclipse-score/lifecycle/pull/830>`_, fixed).
  * - CO_01_03
    - Insertion / sequence of information
    - yes
    - The protocol depends on order: a failure notification is handled before further alive notifications
      count (see "Error Reactions" in :need:`doc__lifecycle_module_architecture`). A stale alive notification
      after a failure could mask the failure.
  * - CO_01_04
    - Corruption of information, inconsistent data
    - yes
    - Same channel as CO_01_02, including
      `#499 <https://github.com/eclipse-score/lifecycle/issues/499>`_.
  * - CO_01_05
    - Asymmetric information sent from a sender to multiple receivers, so that not all defined receivers have the same information
    - no
    - The Health Monitor reports to one Launch Manager only.
  * - CO_01_06
    - Information from a sender received by only a subset of the receivers
    - no
    - As CO_01_05.
  * - CO_01_07
    - Blocking access to a communication channel
    - yes
    - Access to the ring buffer of the Alive interface is guarded by a shared mutex, so a holder that stalls
      blocks the other side, see UI_01_09.

Shared information inputs
^^^^^^^^^^^^^^^^^^^^^^^^^

Same information input used by multiple functions.

.. list-table:: DFA shared information inputs
  :header-rows: 1
  :widths: 10,20,10,20

  * - ID
    - Violation cause shared information inputs
    - Applicability
    - Rationale
  * - SI_01_02
    - Configuration data
    - yes
    - The alive supervision of the Launch Manager (see :need:`feat_arc_dyn__lifecycle__alive_monitor_start`)
      and the notification cycle of the Health Monitor are configured separately and must stay consistent;
      otherwise supervision failures are spurious or masked. The integrator keeps them consistent per
      :need:`aou_req__health_monitor__lm_alive_cycle`.
  * - SI_01_03
    - Constants, or variables, being global to the two software functions
    - no
    - As CO_01_01.
  * - SI_01_04
    - Basic software passes data (read from hardware register and converted into logical information) to two application software functions
    - no
    - Not a specific lifecycle topic, therefore covered at platform DFA.
  * - SI_01_05
    - Data / function parameter arguments / messages delivered by software function to more than one other function
    - no
    - As CO_01_05.

Unintended impact
^^^^^^^^^^^^^^^^^

Unintended impacts to function due to various failures.

.. list-table:: DFA unintended impact
  :header-rows: 1
  :widths: 10,20,10,20

  * - ID
    - Violation cause unintended impact
    - Applicability
    - Rationale
  * - UI_01_01
    - Memory misallocation and leaks
    - no
    - Not a specific lifecycle topic, therefore covered at platform DFA.
  * - UI_01_02
    - Read/Write access to memory allocated to another software element
    - yes
    - Both elements access the shared memory of the Alive interface by design, see CO_01_02 and
      `#499 <https://github.com/eclipse-score/lifecycle/issues/499>`_.
  * - UI_01_03
    - Stack/Buffer under-/overflow
    - no
    - Not a specific lifecycle topic, therefore covered at platform DFA.
  * - UI_01_04
    - Deadlocks
    - no
    - The notifications flow one way, from the Health Monitor to the Launch Manager, without a reply
      (see :need:`feat_arc_dyn__lifecycle__app_health_mon`), so there is no wait cycle. A mutex left locked
      by a terminated holder blocks without a cycle, see UI_01_09.
  * - UI_01_05
    - Livelocks
    - no
    - As UI_01_04: the protocol has no retry cycle between the two elements.
  * - UI_01_06
    - Blocking of execution
    - yes
    - See CO_01_07 and UI_01_09.
  * - UI_01_07
    - Incorrect allocation of execution time
    - yes
    - Wrong scheduling parameters of the monitored application delay the supervision thread of the Health
      Monitor and its reports to the Launch Manager. This is ``HM_FMEA_001`` in
      :need:`doc__health_monitor_fmea`, with the AoU :need:`aou_req__health_monitor__thread_sched`.
  * - UI_01_08
    - Incorrect execution flow
    - no
    - No scenario beyond CO_01_02 to CO_01_04 and UI_01_09.
  * - UI_01_09
    - Incorrect synchronization between software elements
    - yes
    - The Alive client in the monitored application and the Launch Manager access the ring buffer of the
      Alive interface under a process-shared, non-robust ``pthread`` mutex. If the application terminates
      or stalls while holding it, the Launch Manager can block and stop supervising.
  * - UI_01_10
    - CPU time depletion
    - yes
    - A CPU time depletion can starve the Health Monitor and the Launch Manager at the same time, so the
      detecting element fails together with the monitored one. ``HM_FMEA_001`` covers the Health Monitor
      only; the scheduling of the Launch Manager has no assumption of use yet.
  * - UI_01_11
    - Memory depletion
    - no
    - Not a specific lifecycle topic, therefore covered at platform DFA.
  * - UI_01_12
    - Other HW unavailability
    - yes
    - The liveliness of the Launch Manager is supervised by an external watchdog
      (:need:`feat_arc_dyn__lifecycle__watch`). If the hardware path to it is unavailable, the
      supervision of the Launch Manager fails.


DFA
===

For all identified applicable failure initiators, the DFA is performed in the following section.

.. code-block:: rst

    .. feat_saf_dfa:: <Title>
       :violates: <Feature architecture>
       :id: feat_saf_dfa__<Feature>__<Element descriptor>
       :failure_id: <ID from DFA failure initiators :need:`gd_guidl__dfa_failure_initiators`>
       :failure_effect: "description of failure effect of the failure initiator on the element"
       :safety_relevant: <yes|no>
       :mitigated_by: <ID from Feature Requirement | ID from AoU Feature Requirement>
       :mitigation_issue: <ID from Issue Tracker>
       :sufficient: <yes|no>
       :status: <valid|invalid>
       :version: 1

 .. note::   Argument is inside the 'content'. Therefore content is mandatory.

.. attention::
    The above directive must be updated according to your feature DFA.

    - The above "code-block" directive must be updated
    - Fill in all the needed information in the <brackets>
