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

.. document:: Launch Manager Requirements
   :id: doc__launch_manager_requirements
   :status: valid
   :version: 1
   :safety: ASIL_B
   :security: YES
   :realizes: wp__requirements_comp[version==1]


Component Launch Manager Requirements
#####################################

Components
==========

.. note::
   TODO all requirements that are not under the Process heading shall 
   be reworded to speak in terms of components.

.. comp_req:: Verification of configuration validity on compile time
    :id: comp_req__launch_man__comp_dep_ver_cmp_time
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__config_file_verification[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall fail the build if given :term:`invalid configuration<Invalid Configuration>` during compile time.

.. comp_req:: Verification of configuration validity on run time
    :id: comp_req__launch_man__comp_dep_ver_run_time
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__config_file_verification[version==1]
    :status: valid
    :version: 1
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall exit with an error result if given an :term:`invalid configuration<Invalid Configuration>` at startup.


Activating Components
---------------------

.. comp_req:: Component activation timeout
    :id: comp_req__launch_man__comp_activate_tout
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__conditional_startup[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall consider the component activation
    attempt as failed if a component does not reach its :term:`Ready State`
    within the configured timeout in ``deployment_config.ready_timeout_ms``.


Deactivating Components
-----------------------

.. comp_req:: Fast shutdown
    :id: comp_req__launch_man__fast_shutdown_support
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__termination_dependency[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall support fast shutdown by terminating itself
    without considering the started :term:`Processes <Process>`.

    .. note::
        Fast shutdown allows the :term:`Launch Manager` to terminate its own process **normally**, 
        without waiting for the started :term:`Processes <Process>`.
        **Use case:** This is relevant when the system needs to restart quickly, 
        so it shuts down the launch manager in an ordinary manner, but ignores the child processes.

.. comp_req:: Shutdown of components
    :id: comp_req__launch_man__component_shutdown
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__termination_dependency[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    When switching from one :term:`Run Target` to another, the :term:`Launch Manager`
    shall stop the :term:`Components <Component>` of the previous Run Target that the
    new :term:`Run Target` does not depend on, in the dependency order.

.. comp_req:: Launch Manager shutdown
    :id: comp_req__launch_man__launcher_exit_shutdown
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__termination_dependency[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall exit after performing shutdown operation by
    stopping all the :term:`Components <Component>` as per :need:`comp_req__launch_man__component_shutdown`.

.. comp_req:: Dropping process responsibility
    :id: comp_req__launch_man__drop_supervsion
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__running_processes[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support for dropping all surveillance
    and failure reaction activities of :term:`Processes <Process>`.

    .. note::
        **Use case:** When the :term:`Launch Manager` shuts down, selected :term:`Processes <Process>` can be kept alive to 
        continue their execution without interruption.

.. comp_req:: Coordination stop dependency
    :id: comp_req__launch_man__stop_order_spec
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__termination_dependency[version==1]
    :status: invalid
    :tags: unclear
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall permit the stop order of non-dependent processes to be specified.


.. comp_req:: Dangling dependency
    :id: comp_req__launch_man__stop_process_dependents
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__termination_dependency[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall be able to stop a process when all its dependents are stopped if specified in the set of executables.


Conditional Launching
---------------------

.. comp_req:: Configuration of component readiness conditions
    :id: comp_req__launch_man__conf_of_comp_ready_cond
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__conditional_startup[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall support configuration of conditions that
    shall be met before the component is considered to have reached its
    :term:`Ready State`.

.. comp_req:: Dependency based startup order
    :id: comp_req__launch_man__dep_based_startup_order
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__conditional_startup[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall start a component only after all its
    :term:`dependencies <Dependency (between components)>` have successfully reached their :term:`Ready State`.


Ready Conditions
^^^^^^^^^^^^^^^^

.. comp_req:: Ready Condition - OS Process State
    :id: comp_req__launch_man__rc_os_state
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__conditional_startup[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall support a :term:`Ready Condition` that is
    satisfied when the configured binary is launched.

.. comp_req:: Ready Condition - Lifecycle Interface
    :id: comp_req__launch_man__rc_lifecycle
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__conditional_startup[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall support a :term:`Ready Condition` that is
    satisfied when a :term:`Component` notifies the :term:`Lifecycle Interface`.

.. comp_req:: Lifecycle Interface programming languages
    :id: comp_req__launch_man__lifecycle_lang_support
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__prog_lang[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall support Rust and C++ applications to 
    report their :term:`readiness <Ready State>` via the :term:`Lifecycle Interface`.

.. comp_req:: Ready Condition - File state
    :id: comp_req__launch_man__rc_file_state
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__conditional_startup[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall support a :term:`Ready Condition` that is
    satisfied when a configured file path exists or does not exist.

.. comp_req:: Clean exit after Ready
    :id: comp_req__launch_man__rc_clean_exit
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__monitor_processes[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall support configuring, per :term:`Ready Condition`
    of a :term:`Component` with a :term:`Process`, that an exit of the
    :term:`Process` with status 0 after the :term:`Component` reached its
    :term:`Ready State` is not a :term:`Component Failure`. Any other termination,
    and any termination before the :term:`Ready State`, shall remain a
    :term:`Component Failure`. By default, a clean exit shall not be allowed.

    .. note::
        **Use case:** A :term:`Process` that reports its readiness early and
        exits cleanly once its work is done, for example a test driver or a
        process that only initializes a resource.

.. comp_req:: Condition check based on at least one dependency
    :id: comp_req__launch_man__check_dependency_exec
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__conditional_startup[version==1]
    :status: invalid
    :tags: unclear
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide a method to check if at least one dependency has been executed.

.. comp_req:: Condition check for each SWC its dependencies
    :id: comp_req__launch_man__define_swc_dependencies
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__conditional_startup[version==1]
    :status: invalid
    :tags: unclear
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide a way to define for each :term:`SWC` (Software Components), its dependencies.

Processes
---------
Launching Processes
^^^^^^^^^^^^^^^^^^^

.. comp_req:: Forward process information
    :id: comp_req__launch_man__process_input_output
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__sandbox_options[version==1]
    :status: valid
    :valid_from: v2.0.0
    :version: 1
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support to pass the output of one or
    multiple :term:`Processes <Process>` as input arguments to another process.

    .. note::
        This is a similar concept to piping in shell scripting, where the output of one process can be used as the input to another.

.. comp_req:: Multiple instances of an executable
    :id: comp_req__launch_man__multi_start_support
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__running_processes[version==1]
    :status: valid
    :version: 2
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall allow multiple :term:`Components <Component>`
    to reference the same executable, and shall be able to launch them
    concurrently.


Process Configuration
"""""""""""""""""""""
..
    Why does everything map here to feat_req__lifecycle__custom_cond_support?
    When looking at this requirement it seems it is related to Control interface API.

.. comp_req:: Handling process args
    :id: comp_req__launch_man__process_launch_args
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__launch_support[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support for launching a process with a
    given set of arguments.

.. comp_req:: Process user, group IDs support
    :id: comp_req__launch_man__uid_gid_support
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__sandbox_options[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support for launching a process with a
    given :term:`UID`/:term:`GID` (user name/Group Identifier).

.. comp_req:: Process priority support
    :id: comp_req__launch_man__launch_priority_support
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__sandbox_options[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support for launching a process with a
    given priority.

.. comp_req:: CWD support
    :id: comp_req__launch_man__cwd_support
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__sandbox_options[version==1]
    :status: valid
    :valid_from: v1.0.0
    :version: 1
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support for launching a process with a
    given :term:`Working Directory`.

.. comp_req:: Launching terminal
    :id: comp_req__launch_man__terminal_support
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__sandbox_options[version==1]
    :status: valid
    :valid_from: v2.0.0
    :version: 1
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support for launching a terminal or a
    session leader.

.. comp_req:: Standard handle redirection
    :id: comp_req__launch_man__std_handle_redir
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__sandbox_options[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support for stdin, stdout, stderr
    redirection.

.. comp_req:: Non-root support
    :id: comp_req__launch_man__secpol_non_root
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__sandbox_options[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support to be started with security
    policy as non-root.

.. comp_req:: Configurable amount of retries on startup
    :id: comp_req__launch_man__retries_configurable
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__recovery_action_support[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall support restarting the process 
    a configurable amount of times, if the process fails to reach its
    :term:`Ready State`.
    If no retry attempts are successful this shall be considered a
    :term:`Component Failure`.

.. comp_req:: Process capability support
    :id: comp_req__launch_man__capability_support
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__sandbox_options[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support for launching :term:`Processes <Process>`
    with configured OS-specific capabilities and privileges.

    .. note::
       This is security policies on QNX, and capabilities on Linux

.. comp_req:: Supplementary group support
    :id: comp_req__launch_man__supplementary_groups
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__sandbox_options[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support for launching a process with a
    given set of supplementary groups.

.. comp_req:: Scheduling support
    :id: comp_req__launch_man__scheduling_policy
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__sandbox_options[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support for launching a process with
    a certain scheduling policy.

.. comp_req:: CPU runmask support
    :id: comp_req__launch_man__runmask_support
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__sandbox_options[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support for launching a process with a
    given runmask.

.. comp_req:: ASLR support
    :id: comp_req__launch_man__aslr_support
    :reqtype: Functional
    :security: YES
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__sandbox_options[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support for launching a process with
    :term:`ASLR` (Address Space Layout Randomization).

.. comp_req:: Resource limit support
    :id: comp_req__launch_man__process_rlimit_support
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__sandbox_options[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support for launching a process with
    a set of system resource limits (rlimit) which are defined by the
    POSIX-Standard (IEEE Std 1003.1). I.e. RLIMIT_CORE, RLIMIT_CPU,
    RLIMIT_DATA, RLIMIT_FSIZE, RLIMIT_NOFILE, RLIMIT_STACK and RLIMIT_AS.

.. comp_req:: Umask support
    :id: comp_req__launch_man__umask_support
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__sandbox_options[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support for launching a process with a
    given file mode creation mask (umask).

.. comp_req:: Process detach from parent support
    :id: comp_req__launch_man__detach_parent_process
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__sandbox_options[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support for launching a process to
    detach from parent.

    .. note::
        Detaching from the parent process is also known as creating a daemon process.
        **Use case:** There might be processes which need to continue running independently of the launch manager.

.. comp_req:: Launching processes in parallel
    :id: comp_req__launch_man__launch_parallel
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__launch_support[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support for launching :term:`Processes <Process>`
    in parallel.


Terminating Processes
^^^^^^^^^^^^^^^^^^^^^

.. comp_req:: Graceful Process Shutdown
    :id: comp_req__launch_man__graceful_p_shutd
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__process_termination[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    If ``deployment_config.shutdown_timeout_ms`` is configured to a value greater than zero,
    the :term:`Launch Manager` shall send SIGTERM to the child process and wait up to
    the configured timeout for termination. If the process has not terminated within this interval,
    the :term:`Launch Manager` shall send SIGKILL.

    .. note::
        **Rationale:** A child process should be given the opportunity to terminate gracefully,
        allowing it to release allocated resources and perform necessary cleanup operations,
        such as closing file descriptors or shutting down hardware peripherals.

.. comp_req:: Immediate Process Shutdown
    :id: comp_req__launch_man__instant_p_shutd
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__process_termination[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    If ``deployment_config.shutdown_timeout_ms`` is configured to zero, the :term:`Launch Manager`
    shall immediately send SIGKILL to the child process without first sending SIGTERM.

    .. note::
        **Rationale:** Allows immediate termination of child processes when graceful shutdown is not required.


Containers
----------

.. comp_req:: Runtime configuration compliance
    :id: comp_req__launch_man__runtime_config_compat
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__config_file_support[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The launch manager shall provide modular configuration files support for configurations coming from 
    `OCI runtime configuration<https://github.com/opencontainers/runtime-spec/blob/v1.2.0/config.md>`.


Run Targets
===========

.. comp_req:: Launching run target
    :id: comp_req__launch_man__start_named_run_target
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__run_target_support[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall be able to start a named :term:`Run Target`.

.. comp_req:: Run target to component dependencies
    :id: comp_req__launch_man__rt_comp_dep
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__conditional_startup[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support to
    define a :term:`Run Target <Run Target>`
    :term:`dependency <Dependency (between run targets)>` to :term:`Components <Component>`.

.. comp_req:: Run target to run target dependencies
    :id: comp_req__launch_man__rt_rt_dep
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__conditional_startup[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support to
    define a :term:`Run Target <Run Target>`
    :term:`dependency <Dependency (between run targets)>` to another
    :term:`Run Target`.

.. comp_req:: Run Target activation timeout
    :id: comp_req__launch_man__rt_activate_tout
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__conditional_startup[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall consider a :term:`Run Target` activation
    as failed if the activation exceeds the time configured in
    ``run_target.transition_timeout_ms``.

.. comp_req:: Process state
    :id: comp_req__launch_man__process_state_comm
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__process_ordering[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall have a means for the launched :term:`Processes <Process>`
    to communicate a state, which represents the launched processes' internal state,
    to the launcher.

.. comp_req:: Switch between run targets
    :id: comp_req__launch_man__switch_run_targets
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__run_target_support[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall be able to switch between different :term:`run targets <Run target>`.

.. comp_req:: Queue a run target selection
    :id: comp_req__launch_man__queue_rt_selection
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__control_commands[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support queuing a :term:`run target selection <Run target>`
    via the :term:`Control Interface`, to be executed in a First-In-First-Out order.

    .. note::
        **Use case:** Queueing a run target selection allows an ongoing transition and all previously queued and 
        unprocessed selections to complete, ensuring that the system transitions in an orderly manner without 
        abruptly interrupting ongoing processes.

.. comp_req:: Activating a run target that is already active
    :id: comp_req__launch_man__rt_already_active
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__control_commands[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall send a notification of a successful
    :term:`Run Target` activation when it processes an activation request for a
    :term:`Run Target` that is already active.

    .. note::
       **Rationale:** Activating a run target that is already active is a
       no-op, however a state manager should be able to rely on getting the
       same number of notifications as the number of accepted activation
       requests.

.. comp_req:: Force a run target selection
    :id: comp_req__launch_man__force_rt_selection
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__control_commands[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support for forcefully initiating a :term:`run target selection <Run target>` 
    via the :term:`Control Interface` by aborting any ongoing transition and removing any queued selections.

    .. note::
        **Use case:** In emergency cases, transitioning to another run target should happen as fast as possible. 
        E.g., transitioning to the :term:`fallback run target <Fallback Run Target>` should not wait for the 
        ongoing transition to complete or even for queued selections to be processed.


Alive Monitoring
================

.. comp_req:: Alive monitoring failure
    :id: comp_req__launch_man__alive_failure
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__monitor_processes[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall forcefully deactivate a :term:`Component`
    when an alive supervision failure is detected for it, without notifying the
    :term:`Component` and without allowing it to perform any cleanup.
    This is then considered as a :term:`Component Failure`.

.. comp_req:: Global alive supervision switch
    :id: comp_req__launch_man__alive_global_switch
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__liveliness_detection[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide a configurable global switch for
    the alive supervision. When the switch is off, the :term:`Launch Manager`
    shall not alive supervise any :term:`Component`, regardless of the alive
    supervision configured for the :term:`Component`. The switch shall be on
    by default.
    The :term:`Processes <Process>` of :term:`Components <Component>` whose
    alive supervision is turned off only by the switch shall be able to report
    their liveliness unchanged, without effect.

    .. note::
        **Use case:** Turning off the alive supervision of all components at
        once, for example during development or debugging, without changing
        the configuration of every component.

.. comp_req:: Component monitoring during startup
    :id: comp_req__launch_man__failure_detect
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__monitor_processes[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall be able to detect :term:`Component
    failure` throughout the whole lifetime of a :term:`Component`.

.. comp_req:: Monitoring and recovery: adopted process monitoring
    :id: comp_req__launch_man__monitoring_processes
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__monitor_processes[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide support for monitoring adopted
    :term:`Processes <Process>`.

    .. note::
        An adopted process is a process that was not originally launched by the :term:`Launch Manager`.
        **Use case:** There might be processes which are needed to start very early during bootup and
        are therefore launched by the system before the :term:`Launch Manager` takes control.


Recovery Actions
----------------

.. comp_req:: Component failure during run target switch
    :id: comp_req__launch_man__ra_comp_failure_switch
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__recovery_action_support[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall perform the :term:`Run Target` recovery
    action when a :term:`Component Failure` is detected
    and there is an ongoing :term:`Run Target` transition.

.. comp_req:: Component recovery action failure escalation
    :id: comp_req__launch_man__ra_comp_failed_esc
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__recovery_action_support[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall perform the :term:`Run Target` recovery
    action if a :term:`Component` recovery action has failed or is not
    configured.

.. comp_req:: Recovery Action queue preservation
    :id: comp_req__launch_man__rt_queue
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__recovery_action_support[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall resume servicing the :term:`Run Target`
    activation queue, once any :term:`Recovery Action` is finished.

    .. note::
       **Use Case**: Recovery Actions shall be transparent to the user and so
       any transition previously queued shall stay valid.

       Executing recovery action should not have an impact on
       the already queued run target activations.

.. comp_req:: Cancel Recovery Action on forced activation
    :id: comp_req__launch_man__cancel_rt_force
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__recovery_action_support[version==1]
    :status: valid
    :version: 1
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall abort any ongoing :term:`Recovery Action`
    if a **forced** :term:`Run Target` activation request arrives. Then it shall
    process the request as per
    :need:`comp_req__launch_man__force_rt_selection`.

    .. note::
       **Rationale:** Forced run target activations shall act as recovery
       actions, taken by a state manager.

.. comp_req:: Queue Run Target activations during recovery action
    :id: comp_req__launch_man__ra_rt_queue
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__recovery_action_support[version==1]
    :status: valid
    :version: 1
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall process the request as per
    :need:`comp_req__launch_man__queue_rt_selection`.
    if a **non-forced** :term:`Run Target` activation request arrives during a
    :term:`Recovery Action`.

    .. note::
        **Rationale:** State manager is not aware of any ongoing
        :term:`Recovery Actions<Recovery Action>`. The :term:`Recovery Action` shall bring the
        system back into a configured state, so :term:`Launch Manager` can
        resume processing any activations that were previously requested.

.. comp_req:: Report process liveliness
    :id: comp_req__launch_man__report_liveliness
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__liveliness_detection[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall support reporting the liveliness of :term:`components <Component>` 
    via the :need:`logic_arc_int_op__lifecycle__report_alive` interface.

.. comp_req:: Report failed process liveliness 
    :id: comp_req__launch_man__report_failed_live
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__liveliness_detection[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall support reporting the failed liveliness of :term:`components <Component>` 
    via the :need:`logic_arc_int_op__lifecycle__report_failure` interface.

.. comp_req:: Alive reporting programming language support 
    :id: comp_req__launch_man__report_lang_support
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__prog_lang[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall support Rust and C++ applications to report their liveliness.


Recovery Actions
----------------

.. comp_req:: Recovery state manager notification
    :id: comp_req__launch_man__ra_rt_sm_notify
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__recovery_action_support[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall notify the State Manager of a recovery
    action that results in a :term:`Run Target` activation using the 
    :term:`Control Interface`.

.. comp_req:: Run target recovery action failure escalation
    :id: comp_req__launch_man__ra_rt_failed_esc
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__recovery_action_support[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall perform a transition to the
    :term:`Fallback Run Target` if a :term:`Run Target` recovery action fails.

.. comp_req:: Fallback run target recovery action failure escalation
    :id: comp_req__launch_man__ra_fallback_failed_esc
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__recovery_action_support[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall stop servicing the :term:`Watchdog`
    if the transition to the :term:`Fallback Run Target` fails.

Component Recovery Actions
^^^^^^^^^^^^^^^^^^^^^^^^^^

.. comp_req:: Recovery Action - component failure reactivate the component
    :id: comp_req__launch_man__ra_comp_reactivate
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__recovery_action_support[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall support reacting to a
    :term:`Component failure`
    by reactivating the failed :term:`Component`.

.. comp_req:: Recovery Action - component failure switch Run Target
    :id: comp_req__launch_man__ra_comp_switch_rt
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__recovery_action_support[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall support reacting to a
    :term:`Component failure`
    by switching to a configured :term:`Run Target`.

.. comp_req:: Recovery Action - component failure stopping the component
    :id: comp_req__launch_man__ra_comp_stop
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__recovery_action_support[version==1]
    :status: invalid
    :tags: unclear
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall support reacting to a
    :term:`Component failure`
    by stopping the failed :term:`Component`.

.. comp_req:: Recovery Action - component failure replacing component
    :id: comp_req__launch_man__ra_comp_replace
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__recovery_action_support[version==1]
    :status: invalid
    :tags: unclear
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall support reacting to a
    :term:`Component failure`
    by stopping the failed :term:`Component` and then starting a configured
    :term:`Component` instead.

.. comp_req:: Recovery Action - component failure switch to fallback run target
    :id: comp_req__launch_man__ra_comp_fallback
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__recovery_action_support[version==1]
    :status: valid
    :valid_from: v2.0.0
    :version: 1
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall support reacting to a
    :term:`Component failure`
    by switching to the :term:`Fallback Run Target`.

Run Target Recovery Actions
^^^^^^^^^^^^^^^^^^^^^^^^^^^

.. comp_req:: Recovery Action - run target failure switch Run Target
    :id: comp_req__launch_man__ra_rt_switch_rt
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__recovery_action_support[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall support reacting to a
    :term:`Run Target` activation failure
    by switching to a configured :term:`Run Target`.


Watchdog
========

.. comp_req:: Launch manager external watchdog notification
    :id: comp_req__launch_man__lm_ext_watchdog_notify
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__lm_self_health_check[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall trigger a notification to an external
    :term:`Watchdog` for each successful self monitoring test execution.

.. comp_req:: Launch manager external watchdog notification - failed test
    :id: comp_req__launch_man__lm_ext_wdg_failed_test
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__lm_self_health_check[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall not trigger an external :term:`Watchdog`
    notification if an internal health check failed.

.. comp_req:: Launch manager external monitoring configuration
    :id: comp_req__launch_man__lm_ext_watchdog_cfg
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__lm_self_health_check[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall support configuring the :term:`Interval` of
    the internal health check executions.


Logging
=======

.. comp_req:: Logging Component State
    :id: comp_req__launch_man__process_log
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__logging_support[version==1]
    :status: valid
    :version: 2
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall log all :term:`Component` activations and
    deactivations.
    

.. comp_req:: Logging Recovery Action
    :id: comp_req__launch_man__ra_log
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__logging_support[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall log all executions of :term:`Recovery
    Actions <Recovery Action>`.


.. comp_req:: Logging DAG
    :id: comp_req__launch_man__dag_logging_controlif
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__logging_support[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall provide the possibility to log the :term:`DAG`
    in a human readable format, triggered via the :term:`Control Interface`.

.. comp_req:: Configuration dependency view
    :id: comp_req__launch_man__dependency_visu
    :reqtype: Functional
    :security: NO
    :safety: QM
    :derived_from: feat_req__lifecycle__deps_visualization[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall have the means to log the current dependencies in a format that can be visualized when requested.

Configuration file
==================

.. comp_req:: Configuration file support
    :id: comp_req__launch_man__modular_config_support
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__config_file_support[version==1]
    :status: valid
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The launch manager shall provide modular configuration file support to configure process attributes.

.. comp_req:: Global process properties
    :id: comp_req__launch_man__central_default_defines
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__component_group_config[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall be able to centrally define defaults for specific properties for the set of executables.

.. comp_req:: Lazy check of configured commands
    :id: comp_req__launch_man__lazy_check
    :reqtype: Functional
    :security: NO
    :safety: ASIL_B
    :derived_from: feat_req__lifecycle__component_group_config[version==1]
    :status: valid
    :version: 1
    :valid_from: v1.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall check availability of executables in the filesystem only when the executable is required to be executed.

.. comp_req:: Configuration Verification tool
    :id: comp_req__launch_man__offline_config_valid
    :reqtype: Functional
    :security: NO
    :safety: QM
    :derived_from: feat_req__lifecycle__deps_visualization[version==1]
    :status: invalid
    :tags: unclear
    :version: 1
    :valid_from: v2.0.0
    :satisfied_by: comp__lifecycle_launch_manager

    The :term:`Launch Manager` shall have a means to validate the configuration offline.

.. needextend:: c.this_doc() and is_external == False
   :+tags: lifecycle, launch_manager

