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

FMEA (Failure Modes and Effects Analysis)
=========================================

.. document:: Lifecycle FMEA
   :id: doc__lifecycle_fmea
   :status: draft
   :version: 1
   :safety: ASIL_B
   :security: NO
   :realizes: wp__feature_fmea[version==1]

The FMEA applies the fault models of :need:`gd_guidl__fault_models` to the dynamic views of the Alive
interface :need:`logic_arc_int__lifecycle__alive_if`, the interface that the :term:`Launch Manager`
implements and the :term:`Health Monitor` uses: :need:`feat_arc_dyn__lifecycle__alive_monitor_start` and
:need:`feat_arc_dyn__lifecycle__app_health_mon`. The messages are the operations
:need:`logic_arc_int_op__lifecycle__report_alive` and :need:`logic_arc_int_op__lifecycle__report_failure`,
sent by the application, or by the :term:`Health Monitor` in it, to the :term:`Launch Manager`.
The other interfaces of :need:`feat_arc_sta__lifecycle__static_view_arch` are each provided by one
component and are analysed in its component FMEA, :need:`doc__launch_manager_fmea` or
:need:`doc__health_monitor_fmea`.

Failure Mode List
-----------------

.. list-table:: Fault Models for sequence diagrams
    :header-rows: 1
    :widths: 10,20,10,20

    * - ID
      - Failure Mode
      - Applicability
      - Rationale
    * - MF_01_01
      - message is not received (is a subset/more precise description of MF_01_05)
      - yes
      - :need:`feat_saf_fmea__lifecycle__alive_not_received`
    * - MF_01_02
      - message received too late (only relevant if delay is a realistic fault)
      - yes
      - :need:`feat_saf_fmea__lifecycle__alive_late`
    * - MF_01_03
      - message received too early (usually not a problem)
      - yes
      - :need:`feat_saf_fmea__lifecycle__alive_early`
    * - MF_01_04
      - message not received correctly by all recipients (different messages or messages partly lost). Only relevant if the same message goes to multiple recipients.
      - no
      - ReportAlive and ReportFailure have one recipient, the :term:`Launch Manager`, in every dynamic view
        of the Alive interface.
    * - MF_01_05
      - message is corrupted
      - yes
      - :need:`feat_saf_fmea__lifecycle__alive_corrupted`,
        :need:`feat_saf_fmea__lifecycle__alive_wrong_process`
    * - MF_01_06
      - message is not sent
      - yes
      - :need:`feat_saf_fmea__lifecycle__alive_not_sent`
    * - MF_01_07
      - message is unintentionally sent
      - yes
      - :need:`feat_saf_fmea__lifecycle__alive_unintended`
    * - CO_01_01
      - minimum constraint boundary is violated
      - yes
      - Covered by :need:`feat_saf_fmea__lifecycle__alive_early` (more ReportAlive in a reporting cycle
        than the maximum count).
    * - CO_01_02
      - maximum constraint boundary is violated
      - yes
      - Covered by :need:`feat_saf_fmea__lifecycle__alive_late` (fewer ReportAlive in a reporting cycle
        than the minimum count).
    * - EX_01_01
      - Process calculates wrong result(s) (is a subset/more precise description of MF_01_05 or MF_01_04). This failure mode is related to the analysis if e.g. internal safety mechanisms are required (level 2 function, plausibility check of the output, …) because of the size / complexity of the feature.
      - no
      - The evaluation of the Alive Supervision is processing inside the :term:`Launch Manager`, the
        evaluation of the supervisions inside the :term:`Health Monitor`; each is analysed in its component
        FMEA. A wrong result of the sender reaches the interface as an unintended ReportAlive or
        ReportFailure, see :need:`feat_saf_fmea__lifecycle__alive_unintended`.
    * - EX_01_02
      - processing too slow (only relevant if timing is considered)
      - yes
      - Covered by :need:`feat_saf_fmea__lifecycle__alive_late`.
    * - EX_01_03
      - processing too fast (only relevant if timing is considered)
      - yes
      - Covered by :need:`feat_saf_fmea__lifecycle__alive_early`.
    * - EX_01_04
      - loss of execution
      - yes
      - :need:`feat_saf_fmea__lifecycle__alive_eval_lost` for the :term:`Launch Manager`,
        :need:`feat_saf_fmea__lifecycle__alive_not_sent` for the sender.
    * - EX_01_05
      - processing changes to arbitrary process
      - no
      - A change of the control flow inside the :term:`Launch Manager` or the :term:`Health Monitor` is
        analysed in the component FMEA. At the interface it is a missing or an unintended message, see
        :need:`feat_saf_fmea__lifecycle__alive_not_sent` and
        :need:`feat_saf_fmea__lifecycle__alive_unintended`.
    * - EX_01_06
      - processing is not complete (infinite loop)
      - yes
      - Covered by :need:`feat_saf_fmea__lifecycle__alive_eval_lost` and
        :need:`feat_saf_fmea__lifecycle__alive_not_sent`.

FMEA
----

.. feat_saf_fmea:: ReportAlive or ReportFailure not received
   :violates: feat_arc_dyn__lifecycle__alive_monitor_start, feat_arc_dyn__lifecycle__app_health_mon
   :id: feat_saf_fmea__lifecycle__alive_not_received
   :fault_id: MF_01_01
   :failure_effect: A ReportAlive that is not received is missing in its reporting cycle. A ReportFailure that is not received leaves the failure of the application unreported.
   :failure_root_cause: The notification is lost between the application and the Launch Manager.
   :safety_relevant: yes
   :mitigated_by: feat_req__lifecycle__liveliness_detection, feat_req__lifecycle__recovery_action_support
   :sufficient: yes
   :status: valid
   :version: 1

   Fewer ReportAlive than the minimum count of the Alive Supervision (configuration
   :need:`feat_arc_sta__lifecycle__cfg_params_static`) fail the Alive Supervision; the
   :term:`Launch Manager` terminates the process and executes the recovery action
   (:need:`feat_arc_dyn__lifecycle__sup_failure`). A healthy process can be terminated; no failure is hidden.

   ReportFailure only shortens the detection of lost :term:`Liveliness`: the :term:`Health Monitor` stops
   the alive notifications when it detects a failure, so a lost ReportFailure is detected by the Alive
   Supervision as a missing ReportAlive. The worst-case reaction time is therefore that of the Alive
   Supervision, see :need:`feat_saf_fmea__lifecycle__alive_late`.

.. feat_saf_fmea:: ReportAlive or ReportFailure received too late
   :violates: feat_arc_dyn__lifecycle__alive_monitor_start, feat_arc_dyn__lifecycle__app_health_mon
   :id: feat_saf_fmea__lifecycle__alive_late
   :fault_id: MF_01_02
   :failure_effect: The loss of Liveliness of a process is detected later than the fault tolerant time interval allows.
   :failure_root_cause: Delayed scheduling of the sender or of the Launch Manager, or an Alive Supervision configuration whose reporting cycle and failure tolerance exceed the time budget.
   :safety_relevant: yes
   :mitigated_by: feat_req__lifecycle__liveliness_detection, aou_req__health_monitor__ftti_budget
   :sufficient: no
   :status: draft
   :version: 1

   A ReportAlive outside its reporting cycle counts as missing in that cycle (see
   :need:`feat_saf_fmea__lifecycle__alive_not_received`). The time to detect a lost :term:`Liveliness` is
   bounded by the configured reporting cycle and failure tolerance of the Alive Supervision
   (:need:`feat_arc_sta__lifecycle__cfg_params_static`) plus up to one polling cycle of the
   :term:`Launch Manager` (:need:`dec_rec__lifecycle__lm_alive_polling`). A late ReportFailure does not
   extend this bound, since the :term:`Health Monitor` has already stopped the alive notifications.

   For a process that uses the :term:`Health Monitor`, :need:`aou_req__health_monitor__ftti_budget`
   requires the integrator to show that this time fits the fault tolerant time interval. For a process
   that calls ReportAlive directly, no assumption of use requires it. To be sufficient, the feature needs an
   assumption of use that the integrator configures the Alive Supervision of every supervised process so
   that the worst-case reaction time is within its fault tolerant time interval.

.. feat_saf_fmea:: ReportAlive received too early
   :violates: feat_arc_dyn__lifecycle__alive_monitor_start, feat_arc_dyn__lifecycle__app_health_mon
   :id: feat_saf_fmea__lifecycle__alive_early
   :fault_id: MF_01_03
   :failure_effect: More ReportAlive than the maximum count arrive in a reporting cycle.
   :failure_root_cause: The sender runs faster than configured, for example in a loop that no longer waits for its cycle.
   :safety_relevant: yes
   :mitigated_by: feat_req__lifecycle__liveliness_detection, feat_req__lifecycle__recovery_action_support
   :sufficient: yes
   :status: valid
   :version: 1

   The Alive Supervision has a maximum expected count of alive notifications per reporting cycle
   (:need:`feat_arc_sta__lifecycle__cfg_params_static`). A cycle above it is a failed cycle; beyond the
   failure tolerance, the Alive Supervision fails and the recovery action follows
   (:need:`feat_arc_dyn__lifecycle__sup_failure`). ReportFailure has no expected time, so it cannot be
   early.

.. feat_saf_fmea:: ReportAlive or ReportFailure corrupted
   :violates: feat_arc_dyn__lifecycle__alive_monitor_start, feat_arc_dyn__lifecycle__app_health_mon
   :id: feat_saf_fmea__lifecycle__alive_corrupted
   :fault_id: MF_01_05
   :failure_effect: A notification is not recognised, or ReportAlive and ReportFailure are taken for each other.
   :failure_root_cause: Corruption of the notification between the application and the Launch Manager.
   :safety_relevant: yes
   :mitigated_by: feat_req__lifecycle__liveliness_detection, feat_req__lifecycle__recovery_action_support
   :sufficient: yes
   :status: valid
   :version: 1

   Both operations carry no data. A notification that is not recognised has the effect of
   :need:`feat_saf_fmea__lifecycle__alive_not_received`. A ReportAlive taken for a ReportFailure fails
   the Alive Supervision of a healthy process, which is terminated and recovered. A ReportFailure taken for
   a ReportAlive is one additional alive notification; the :term:`Health Monitor` has stopped the alive
   notifications on the failure, and the Alive Supervision detects the missing ones.

.. feat_saf_fmea:: ReportAlive attributed to another process
   :violates: feat_arc_dyn__lifecycle__alive_monitor_start, feat_arc_dyn__lifecycle__app_health_mon
   :id: feat_saf_fmea__lifecycle__alive_wrong_process
   :fault_id: MF_01_05
   :failure_effect: The Launch Manager counts a ReportAlive for a process that did not send it, so the loss of Liveliness of that process is not detected.
   :failure_root_cause: Corruption or masquerading of the sender of a notification, for example by another process writing into the IPC buffer of the notifications.
   :safety_relevant: yes
   :sufficient: no
   :status: draft
   :version: 1

   The applications write their notifications into an IPC buffer that the :term:`Launch Manager` polls
   (:need:`dec_rec__lifecycle__lm_alive_polling`). The feature architecture does not define how the
   :term:`Launch Manager` attributes a notification to the process that sent it, nor how this attribution is
   protected against another process. To be sufficient, the feature needs a requirement that a notification
   is attributed only to the process that sent it, or an assumption of use that restricts the access to the
   IPC channel of a process to that process and the :term:`Launch Manager`.

.. feat_saf_fmea:: ReportAlive or ReportFailure not sent
   :violates: feat_arc_dyn__lifecycle__alive_monitor_start, feat_arc_dyn__lifecycle__app_health_mon
   :id: feat_saf_fmea__lifecycle__alive_not_sent
   :fault_id: MF_01_06
   :failure_effect: The Launch Manager receives no ReportAlive, or no ReportFailure for a failure of the application.
   :failure_root_cause: The application or its Health Monitor has crashed, hangs, loops, is not scheduled, or has detected a failure and stopped the alive notifications.
   :safety_relevant: yes
   :mitigated_by: feat_req__lifecycle__liveliness_detection, feat_req__lifecycle__recovery_action_support
   :sufficient: yes
   :status: valid
   :version: 1

   A missing ReportAlive is the failure that the Alive Supervision detects, with the reaction of
   :need:`feat_arc_dyn__lifecycle__sup_failure`. A missing ReportFailure has the effect described in
   :need:`feat_saf_fmea__lifecycle__alive_not_received`.

.. feat_saf_fmea:: ReportAlive or ReportFailure unintended sent
   :violates: feat_arc_dyn__lifecycle__alive_monitor_start, feat_arc_dyn__lifecycle__app_health_mon
   :id: feat_saf_fmea__lifecycle__alive_unintended
   :fault_id: MF_01_07
   :failure_effect: A ReportAlive is sent although the application has failed, so its loss of Liveliness is not detected.
   :failure_root_cause: The application keeps calling ReportAlive from a part that still runs while its safety-relevant processing has failed, or the Health Monitor reports alive after it detected a failure.
   :safety_relevant: yes
   :mitigated_by: aou_req__health_monitor__cfg_derivation, aou_req__health_monitor__host_integrity
   :sufficient: no
   :status: draft
   :version: 1

   An unintended ReportFailure fails the Alive Supervision; the process is terminated and recovered
   (:need:`feat_arc_dyn__lifecycle__sup_failure`). No failure is hidden.

   An unintended ReportAlive within the expected count is not detected by the Alive Supervision; above the
   maximum count it is :need:`feat_saf_fmea__lifecycle__alive_early`. For a process that uses the
   :term:`Health Monitor`, the :term:`Health Monitor` stops the alive notifications when a supervision
   fails (:need:`feat_arc_dyn__lifecycle__app_health_mon`), the integrator places the reporting calls where they
   reflect the safety-relevant behaviour (:need:`aou_req__health_monitor__cfg_derivation`), and the
   protection of the :term:`Health Monitor` against its host process is
   :need:`aou_req__health_monitor__host_integrity`, as decided in
   :need:`dec_rec__lifecycle__in_process_health_monitor`. For a process that calls ReportAlive directly, no
   requirement or assumption of use states when it may report alive. To be sufficient, the feature needs an
   assumption of use that an application calls ReportAlive only while its safety-relevant processing makes
   progress.

.. feat_saf_fmea:: Launch Manager stops evaluating the Alive Supervision
   :violates: feat_arc_dyn__lifecycle__alive_monitor_start
   :id: feat_saf_fmea__lifecycle__alive_eval_lost
   :fault_id: EX_01_04
   :failure_effect: The Launch Manager no longer evaluates the Alive Supervision, so no loss of Liveliness of any process is detected.
   :failure_root_cause: The Launch Manager crashes, hangs, loops or is not scheduled.
   :safety_relevant: yes
   :mitigated_by: feat_req__lifecycle__lm_self_health_check
   :sufficient: no
   :status: draft
   :version: 1

   The :term:`Launch Manager` monitors itself cyclically and sends alive notifications to an external
   monitor, which triggers its error reaction when they stop (:need:`feat_arc_dyn__lifecycle__watch`). The
   external monitor is outside S-CORE. To be sufficient, the feature needs an assumption of use that the
   integrator provides the external monitor and the Watchdog Proxy.
