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

Component Architecture Documentation
====================================

.. document:: Launch Manager Architecture
   :id: doc__launch_manager_architecture
   :status: draft
   :version: 1
   :safety: ASIL_B
   :security: YES
   :realizes: wp__component_arch[version==1]


Overview
--------

.. comp:: Launch Manager
   :id: comp__lifecycle_launch_manager
   :status: valid
   :version: 1
   :safety: ASIL_B
   :implements: logic_arc_int__lifecycle__controlif[version==1],
                logic_arc_int__lifecycle__alive_if[version==1],
                logic_arc_int__lifecycle__lifecycle_if[version==1]
   :uses: logic_arc_int__log_cpp__logging[version==1],
          logic_arc_int__os__unistd[version==1],
          logic_arc_int__os__libcpp[version==1],
          logic_arc_int__os__stat[version==1],
          logic_arc_int__os__mman[version==1],
          logic_arc_int__baselibs__result[version==1],
          logic_arc_int__baselibs__flatbuffers[version==1],
          logic_arc_int__baselibs__filesystem[version==1],
          logic_arc_int__baselibs__string_view[version==1],
          logic_arc_int__baselibs__scoped_function[version==1],
          logic_arc_int__communication__user[version==1]
   :security: NO
   :belongs_to: feat__lifecycle[version==1]

    The :term:`Launch Manager` is a component that provides a framework for
    managing the lifecycle of any processes in the S-CORE platform.
    It allows for launching, monitoring, and controlling processes based on
    defined configurations and requirements.
    As such, it is a central part of the lifecycle management in S-CORE and
    knows about the state of all processes in the system.

    It's foreseen ECU projects will need a custom state management to fulfill
    ECU-project specific requirements.
    The S-CORE stack will offer a framework to control application lifecycle,
    but will not specify the State Manager.


Requirements Linked to Component Architecture
---------------------------------------------

.. code-block:: none

   .. needtable:: Overview of Component Requirements
      :style: table
      :columns: title;id
      :filter: search("comp_arch_sta__archdes$", "fulfils_back")
      :colwidths: 70,30

Description
-----------

<General Description>

<Design Decisions - For the documentation of the decision the :need:`gd_temp__change_decision_record` can be used.>

<Design Constraints>

Rationale Behind Architecture Decomposition
*******************************************

Mandatory: A motivation for the decomposition or reason for not further splitting it into internal components.

.. note:: Common decisions across components / cross-cutting concepts are at the higher level.

Static Architecture
-------------------

.. comp_arc_sta:: Launch Manager Static View
   :id: comp_arc_sta__launch_manager__lm
   :status: valid
   :version: 1
   :safety: ASIL_B
   :security: NO
   :belongs_to: comp__lifecycle_launch_manager[version==1]
   :fulfils: comp_req__launch_man__process_launch_args[version==1],
             comp_req__launch_man__uid_gid_support[version==1],
             comp_req__launch_man__supplementary_groups[version==1],
             comp_req__launch_man__secpol_non_root[version==1],
             comp_req__launch_man__cwd_support[version==1],
             comp_req__launch_man__launch_priority_support[version==1],
             comp_req__launch_man__scheduling_policy[version==1],
             comp_req__launch_man__lazy_check[version==1],
             comp_req__launch_man__rt_comp_dep[version==1],
             comp_req__launch_man__rt_rt_dep[version==1]

   .. needarch::
      :scale: 50
      :align: center

      {{ draw_component(need(), needs) }}

Dynamic Architecture
--------------------

.. comp_arc_dyn:: Run Target Switch
   :id: comp_arc_dyn__launch_manager__rt_switch
   :status: valid
   :version: 1
   :safety: ASIL_B
   :security: NO
   :belongs_to: comp__lifecycle_launch_manager[version==1]
   :fulfils: comp_req__launch_man__switch_run_targets[version==1],
             comp_req__launch_man__component_shutdown[version==1],
             comp_req__launch_man__stop_process_dependents[version==1],
             comp_req__launch_man__dep_based_startup_order[version==1],
             comp_req__launch_man__launch_parallel[version==1],
             comp_req__launch_man__rt_activate_tout[version==1]

   .. uml:: assets/lm_run_target_switch.puml
      :align: center

.. comp_arc_dyn:: Component Start
   :id: comp_arc_dyn__launch_manager__comp_start
   :status: valid
   :version: 1
   :safety: ASIL_B
   :security: NO
   :belongs_to: comp__lifecycle_launch_manager[version==1]
   :fulfils: comp_req__launch_man__retries_configurable[version==1],
             comp_req__launch_man__rc_os_state[version==1],
             comp_req__launch_man__ra_comp_switch_rt[version==1]

   .. uml:: assets/lm_component_start.puml
      :align: center

.. comp_arc_dyn:: Component Stop
   :id: comp_arc_dyn__launch_manager__comp_stop
   :status: valid
   :version: 1
   :safety: ASIL_B
   :security: NO
   :belongs_to: comp__lifecycle_launch_manager[version==1]
   :fulfils: comp_req__launch_man__graceful_p_shutd[version==1],
             comp_req__launch_man__instant_p_shutd[version==1]

   .. uml:: assets/lm_component_stop.puml
      :align: center

.. comp_arc_dyn:: Activation Request During Recovery
   :id: comp_arc_dyn__launch_manager__recovery
   :status: valid
   :version: 1
   :safety: ASIL_B
   :security: NO
   :belongs_to: comp__lifecycle_launch_manager[version==1]
   :fulfils: comp_req__launch_man__cancel_rt_force[version==1],
             comp_req__launch_man__ra_rt_queue[version==1],
             comp_req__launch_man__rt_queue[version==1]

   .. uml:: assets/lm_request_during_recovery.puml
      :align: center

Interfaces
----------

.. real_arc_int:: Lifecycle C++ Interface
   :id: real_arc_int__launch_manager__lifecycle_cpp
   :security: NO
   :safety: ASIL_B
   :status: valid
   :version: 1
   :fulfils: comp_req__launch_man__lifecycle_lang_support[version==1],
             comp_req__launch_man__rc_lifecycle[version==1],
             comp_req__launch_man__process_state_comm[version==1]
   :language: cpp

.. real_arc_int:: Lifecycle Rust Interface
   :id: real_arc_int__launch_manager__lifecycle_rust
   :security: NO
   :safety: ASIL_B
   :status: valid
   :version: 1
   :fulfils: comp_req__launch_man__lifecycle_lang_support[version==1],
             comp_req__launch_man__rc_lifecycle[version==1],
             comp_req__launch_man__process_state_comm[version==1]
   :language: rust

.. real_arc_int:: Alive C++ Interface
   :id: real_arc_int__launch_manager__alive_cpp
   :security: NO
   :safety: ASIL_B
   :status: valid
   :version: 1
   :fulfils: comp_req__launch_man__report_lang_support[version==1]
   :language: cpp

.. real_arc_int:: Alive Rust Interface
   :id: real_arc_int__launch_manager__alive_rust
   :security: NO
   :safety: ASIL_B
   :status: valid
   :version: 1
   :fulfils: comp_req__launch_man__report_lang_support[version==1]
   :language: rust

.. real_arc_int:: Control C++ Interface
   :id: real_arc_int__launch_manager__control_cpp
   :security: NO
   :safety: ASIL_B
   :status: valid
   :version: 1
   :fulfils: comp_req__launch_man__queue_rt_selection[version==1],
             comp_req__launch_man__force_rt_selection[version==1],
             comp_req__launch_man__ra_rt_sm_notify[version==1]
   :language: cpp

Internal Components
-------------------

tbd
