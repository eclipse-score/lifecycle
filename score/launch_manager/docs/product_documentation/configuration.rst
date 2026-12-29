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

..
   [TODO] Most of this file should be generated in #146

.. _lm_config:

Configuration
*************

This section describes all configuration parameters.

.. _lm_conf_measurement_units:

Measurement units
=================

This section provides an overview of the measurement units used within the configuration and explains how they ensure consistent representation of values within the system.

.. _lm_conf_time_intervals:

Time intervals
--------------

All time values in the **Launch Manager** configuration are specified in **milliseconds**.

Using a consistent unit prevents ambiguity and makes the configuration values easier to compare and understand.

.. _lm_conf_memory:

Memory
------

All configuration values representing memory sizes are specified in **bytes**.

For example:

* ``1000`` represents one kilobyte (kB), following the **SI** standard.
* ``1024`` represents one kibibyte (KiB), following the **IEC** standard.

Storing memory values in bytes ensures that all size-related settings remain precise and unambiguous.

.. _lm_conf_configuration_schema:

Configuration schema
====================

This section provides a detailed description of the **Launch Manager**
configuration schema. This section is organized to facilitate understanding,
starting with common building blocks and then proceeding to the top-level
configuration properties.

The **Launch Manager** configuration leverages reusable definitions, primarily
found within the standard ``$defs`` object. These reusable types are the
fundamental building blocks of the **Launch Manager** configuration. A thorough
understanding of these types simplifies comprehension of the overall
configuration structure and the interaction between different settings.

.. _lm_conf_reusable_types:

Reusable types
--------------

The following sections describe the reusable types that form the basis of the **Launch Manager** configuration.

.. _lm_conf_recovery_action_object_:

recovery_action (object)
^^^^^^^^^^^^^^^^^^^^^^^^

**Description:**
  Defines a reusable type that specifies recovery actions to execute when an
  error or failure occurs. This object must contain exactly one of the defined
  recovery actions.

**Properties:**

restart (object, optional)
    Description: Defines a recovery action that attempts to reactivate the failed component.
    Only the affected component is reactivated, while dependent components continue running and the active **Run Target** remains active.
    The action takes no parameters and must be specified as an empty object (``"restart": {}``). If reactivation fails, the **Launch Manager** activates the ``fallback_run_target``.
    Only supported for components (``deployment_config.recovery_action``), not for **Run Targets**.

switch_run_target (object, optional)
    Description: Defines a recovery action that switches to a different **Run Target**. This can be a new **Run Target** or the current one to retry its activation.

switch_run_target.run_target (string, optional)
    Description: Specifies the name of the **Run Target** that the **Launch Manager** should switch to upon failure.

.. _lm_conf_run_target_object_:

run_target (object)
^^^^^^^^^^^^^^^^^^^

**Description:**
  Defines a reusable type that specifies configuration parameters for a **Run Target**, outlining a particular operational mode for the system.

**Properties:**

description (string, optional)
    Description: Specifies a user-defined description of the **Run Target's** purpose or operational context.

depends_on (array of strings, optional)
    Description: Specifies the names of components and other **Run Targets** that must be successfully activated when this **Run Target** is activated. This defines the dependencies for a given operational mode.
    Items: Each item is a string specifying the name of a component or **Run Target** on which this **Run Target** depends.

transition_timeout_ms (integer, optional)
    Description: Specifies the time limit, in milliseconds, for the **Run Target** transition to complete. If this limit is exceeded, the transition is considered failed.
    Constraint: Must be greater than 0.

recovery_action (object, optional)
    Description: Specifies the recovery action to execute when a component assigned to this **Run Target** fails. This action is limited to ``switch_run_target`` operations.
    Reference: This property refers to the ``recovery_action`` reusable type defined in this schema, specifically enforcing the ``switch_run_target`` option.

.. _lm_conf_component_properties_object_:

component_properties (object)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Description:**
  Defines a reusable type that captures essential characteristics of a software component, influencing how the **Launch Manager** interacts with it.

**Properties:**

binary_name (string, optional)
    Description: Specifies the relative path of the executable file within the directory defined by ``deployment_config.bin_dir``. The final executable path is resolved as ``{deployment_config.bin_dir}/{binary_name}``. Example values include simple filenames (e.g., ``test_app1``) or paths to executables within subdirectories (e.g., ``bin/test_app1``).
    A component runs a process if and only if it sets ``binary_name``. A component without ``binary_name`` starts no process, see :ref:`lm_conf_components_without_a_process`.
    Constraint: Must not be empty. Not allowed in ``defaults``.

depends_on (array of strings, optional)
    Description: Specifies the names of components that this component depends on. Each specified dependency must be initialized and reach its **Ready State** before the **Launch Manager** starts this component. This ensures proper startup order.
    Items: Each item is a string specifying the name of a component on which this component depends.

process_arguments (array of strings, optional)
    Description: Specifies an ordered list of command-line arguments to be passed to the component at startup.
    Items: Each item is a string specifying a single command-line argument token as a UTF-8 string; the order of arguments is preserved.
    Constraint: Only allowed with ``binary_name``.

ready_condition (object, optional)
    Description: Defines the single condition under which the component completes its initializing state and enters the **Ready State**. Exactly one of the conditions below must be configured. The ready condition is replaced as a whole and never merged with the one from ``defaults``.
    Default: ``running_reported`` for a component with a process. A component without a process and without a ready condition is ready once all its dependencies are ready.

    A process that terminates on its own is a failure with every ready condition except ``process_exited``, before and after the component is ready and whatever the exit status, unless the ready condition sets ``clean_exit_allowed``. The configured recovery action applies. A termination requested by the **Launch Manager** (deactivation, shutdown) is never a failure.

    ``clean_exit_allowed`` (boolean, optional) is available for ``process_started``, ``running_reported``, ``file_state`` and ``delay``. With ``true``, an exit of the process with status 0 after the component became ready is not a failure. Any other termination stays a failure, and before the component is ready any termination is a failure. After the clean exit, the component stays ready and its dependents keep running. The alive supervision of the component ends with the exit. Since the field belongs to the ready condition, it is replaced with it as a whole and not inherited separately from ``defaults``. Only allowed with ``binary_name``. Default: ``false``.

ready_condition.process_started (object, optional)
    Description: The component is ready once its process has been spawned successfully. Use this for a process that does not use the lifecycle API.
    Constraint: May only contain ``clean_exit_allowed``. Only allowed with ``binary_name``.

ready_condition.running_reported (object, optional)
    Description: The component is ready once its process reports ``kRunning`` via the lifecycle API. Only with this ready condition the **Launch Manager** creates the channel the process reports through.
    Constraint: May only contain ``clean_exit_allowed``. Only allowed with ``binary_name``.

ready_condition.process_exited (object, optional)
    Description: The component is ready once its process exits with status 0. Use this for a process that runs to completion, for example a setup script. The exit is the ready condition itself, so ``clean_exit_allowed`` is not available.
    Constraint: Must be an empty object (``{}``). Only allowed with ``binary_name``.

ready_condition.file_state (object, optional)
    Description: The component is ready once a file reaches the required state. For a component without a process, the **Launch Manager** starts checking once all dependencies are ready.

ready_condition.file_state.file_path (string, required)
    Description: Specifies the absolute path to the file being watched.

ready_condition.file_state.state (string, optional)
    Description: Specifies the required existence state of the file.
    Allowed values:

    * ``"Exists"``: The component is ready when the file at ``file_path`` exists.
    * ``"NotExisting"``: The component is ready when the file at ``file_path`` does not exist.

    Default: ``"Exists"``

ready_condition.file_state.polling_interval_ms (integer, optional)
    Description: Specifies the time interval, in milliseconds, at which the **Launch Manager** checks the file existence state.
    Constraint: Must be greater than 0.
    Default: ``10``

ready_condition.delay (object, optional)
    Description: The component is ready a fixed time after its process was created, or after its dependencies became ready for a component without a process. Intended for components without an observable ready state.

ready_condition.delay.delay_ms (integer, required)
    Description: Specifies the time, in milliseconds, after which the component is considered ready.
    Constraint: Must be greater than 0 and less than ``deployment_config.ready_timeout_ms``.

alive_supervision (object, optional)
    Description: Defines the alive supervision of the component. Like any other block, it is merged field by field from ``defaults``. Only ``enabled`` decides whether the component is supervised, the other fields are only the parameters of the supervision.
    Constraint: Only allowed with ``binary_name``. Ignored from ``defaults`` for a component without a process.
    If a component configures parameters, but the supervision ends up disabled, the configuration script prints a warning.

alive_supervision.enabled (boolean, optional)
    Description: Specifies whether the component is alive supervised. The global switch ``launch_manager.alive_supervision.enabled`` can turn off the supervision of all components.
    Constraint: ``true`` is only allowed with the ready condition ``running_reported``. If ``defaults`` enable the supervision, every component with a process has to use ``running_reported`` or disable it.
    Default: ``false``

alive_supervision.reporting_cycle_ms (integer, optional)
    Description: Specifies the duration, in milliseconds, of the time interval used to verify that the component sends alive notifications within the expected time frame.
    Constraint: Must be greater than 0.

alive_supervision.failed_cycles_tolerance (integer, optional)
    Description: Specifies the maximum number of consecutive reporting cycle failures. Once the number of failed cycles exceeds this maximum, the **Launch Manager** triggers the configured recovery action.
    Constraint: Must be 0 or greater.

alive_supervision.min_indications (integer, optional)
    Description: Specifies the minimum number of checkpoints that must be reported within each configured ``reporting_cycle_ms``.
    Constraint: Must be 0 or greater.

alive_supervision.max_indications (integer, optional)
    Description: Specifies the maximum number of checkpoints that may be reported within each configured ``reporting_cycle_ms``.
    Constraint: Must be 0 or greater.

role (string, optional)
    Description: Marks a component that needs special treatment from the **Launch Manager**.
    Allowed values:

    * ``"StateManager"``: The component is the **State Manager**. The **Launch Manager** passes it the IPC connection it uses to request **Run Target** changes.

    Constraint: Only allowed with ``binary_name``. Not allowed in ``defaults``.

.. _lm_conf_components_without_a_process:

Components without a process
""""""""""""""""""""""""""""

A component without ``binary_name`` starts no process. It is used to group dependencies, or to wait for a
resource which is provided outside of the **Launch Manager**. It is ready:

* as soon as all its dependencies are ready, if it configures no ``ready_condition``;
* once its ``file_state`` or ``delay`` ready condition is met, after its dependencies are ready.

Settings from ``defaults`` which only apply to a process are ignored for such a component: the default
``ready_condition``, ``alive_supervision``, ``process_arguments``, and the process specific ``deployment_config``
settings ``bin_dir``, ``working_dir``, ``environmental_variables``, ``sandbox`` and ``shutdown_timeout_ms``. The
component must not configure these settings itself. ``ready_timeout_ms``, ``activation_attempts``,
``activation_retry_delay_ms`` and ``recovery_action`` apply as for every component.

.. code-block:: json

    "components": {
        "network_up": {
            "component_properties": {
                "depends_on": ["eth_driver", "dhcp_client"]
            }
        },
        "gpu_device": {
            "component_properties": {
                "depends_on": ["gpu_driver"],
                "ready_condition": { "file_state": { "file_path": "/dev/gpu0" } }
            }
        }
    }

.. _lm_conf_deployment_config_object_:

deployment_config (object)
^^^^^^^^^^^^^^^^^^^^^^^^^^

**Description:**
  Defines a reusable type that contains configuration parameters specific to a particular deployment environment or system setup.

**Properties:**

ready_timeout_ms (integer, optional)
    Description: Specifies the maximum time, in milliseconds, allowed for the component to reach its **Ready State**. The timeout is measured from when the component's process is created, or from when the dependencies of a component without a process are ready, until the ready condition specified in ``component_properties.ready_condition`` is met.
    Constraint: Must be greater than 0.

shutdown_timeout_ms (integer, optional)
    Description: Specifies the maximum time, in milliseconds, allowed for the component to terminate after it receives a SIGTERM signal from the **Launch Manager**. The timeout is measured from when the **Launch Manager** sends the SIGTERM signal until the operating system notifies the **Launch Manager** that the child process has terminated. **Please note** that if ``deployment_config.shutdown_timeout_ms`` is configured to zero, the Launch Manager sends SIGKILL instead of SIGTERM, terminating the component immediately.
    Constraint: Only allowed for a component with ``binary_name``. Ignored from ``defaults`` for a component without a process.

environmental_variables (object, optional)
    Description: Defines the set of environment variables passed to the component at startup.
    Constraint: Only allowed for a component with ``binary_name``. Ignored from ``defaults`` for a component without a process.
    Additional properties: Each key represents an environment variable name, and its value (a string) specifies the environment variable's value. An empty string is allowed and represents an intentionally empty environment variable.

bin_dir (string, optional)
    Description: Specifies the absolute filesystem path to the directory where the component's executable is installed.
    Constraint: Only allowed for a component with ``binary_name``. Ignored from ``defaults`` for a component without a process.

working_dir (string, optional)
    Description: Specifies the directory to be used as the working directory for the component during execution. If not defined, the binary's directory (``bin_dir``) is used as the working directory by default.
    Constraint: Only allowed for a component with ``binary_name``. Ignored from ``defaults`` for a component without a process.

activation_attempts (integer, optional)
    Description: Specifies the total number of attempts, including the first one, the **Launch Manager** makes to activate a component if it fails to reach its **Ready State**. A value of 1 means the component is started once and not retried. If the component fails to reach its **Ready State** after all attempts, the corresponding **Run Target** activation or recovery action fails.
    Constraint: Must be between 1 and 255 inclusive.
    Default: 1

activation_retry_delay_ms (integer, optional)
    Description: Specifies the delay duration, in milliseconds, that the **Launch Manager** waits before each activation retry.
    Constraint: Must be between 0 and 4294967295 inclusive.
    Default: 0

recovery_action (object, optional)
    Description: Specifies the recovery action to execute when the component malfunctions outside of a **Run Target** activation. Either ``restart`` to reactivate only this component, or ``switch_run_target`` to switch to another **Run Target**.
    Reference: This property refers to the ``recovery_action`` reusable type defined in this schema.

sandbox (object, optional)
    Description: Defines the sandbox configuration parameters that isolate and constrain the component's runtime execution, enhancing system security and stability.
    Constraint: Only allowed for a component with ``binary_name``. Ignored from ``defaults`` for a component without a process.

sandbox.uid (integer, optional)
    Description: Specifies the POSIX user ID (UID) under which this component executes.
    Constraint: Must be 0 or greater.

sandbox.gid (integer, optional)
    Description: Specifies the primary POSIX group ID (GID) under which this component executes.
    Constraint: Must be 0 or greater.

sandbox.supplementary_group_ids (array of integers, optional)
    Description: Specifies the list of supplementary POSIX group IDs (GIDs) assigned to this component. These provide additional access permissions.
    Items: Each item is an integer specifying a single supplementary POSIX group ID (GID).
    Constraint: Each item must be 0 or greater.

sandbox.security_policy (string, optional)
    Description: Specifies the security policy or confinement profile name (such as an SELinux or AppArmor profile) assigned to the component, dictating its operating privileges.

sandbox.scheduling_policy (string, optional)
    Description: Specifies the scheduling policy applied to the component's initial thread. Supported values correspond to OS-defined policies (e.g., ``SCHED_FIFO``, ``SCHED_RR``, ``SCHED_OTHER``). Custom string values may also be supported depending on the operating system.

sandbox.scheduling_priority (integer, optional)
    Description: Specifies the scheduling priority applied to the component's initial thread, influencing its allocation of CPU time.

sandbox.rlimits (object, optional)
    Description: Defines the POSIX resource limits (rlimits) applied to the component before it is executed.

    Each key names a resource limit specified by POSIX.1 (XSI). For the meaning of a limit and the behaviour when it is exceeded, see ``setrlimit(2)`` and IEEE Std 1003.1 ``<sys/resource.h>``.

    A value is either a single integer, which is shorthand for an equal soft and hard limit, or an object with explicit ``soft`` and ``hard`` members. Either bound may be the literal string ``"unlimited"`` instead of an integer. Units are documented for each value separately.

sandbox.rlimits.RLIMIT_AS (integer or object, optional)
    Description: Specifies the maximum size, in bytes, of the component's total virtual address space.

sandbox.rlimits.RLIMIT_CORE (integer or object, optional)
    Description: Specifies the maximum size, in bytes, of a core dump file the component may produce; 0 disables core dumps.

sandbox.rlimits.RLIMIT_CPU (integer or object, optional)
    Description: Specifies the maximum amount of CPU time, in seconds, the component may accumulate over its entire lifetime.

sandbox.rlimits.RLIMIT_DATA (integer or object, optional)
    Description: Specifies the maximum size, in bytes, of the component's data segment.

sandbox.rlimits.RLIMIT_FSIZE (integer or object, optional)
    Description: Specifies the maximum size, in bytes, of a file the component may create. Note: This is currently not supported on QNX8 and always fails.

sandbox.rlimits.RLIMIT_NOFILE (integer or object, optional)
    Description: Specifies the highest file descriptor number the component may use, plus one.

sandbox.rlimits.RLIMIT_STACK (integer or object, optional)
    Description: Specifies the maximum size, in bytes, of the component's process stack; applied before the component's executable image is loaded.

sandbox.affinity_mask (string, optional)
    Description: Specifies the affinity mask defining on which CPU cores the component may be scheduled, as a hexadecimal string prefixed with ``0x`` (e.g. ``"0x3"``). Bit 0 corresponds to core 0, bit 1 to core 1, and so on; up to 64 cores are supported. For example, ``"0x5"`` selects cores 0 and 2. If not configured, the component inherits the CPU affinity of the **Launch Manager** itself, i.e. no affinity system call is made on its behalf.
    Constraint: Must be a hexadecimal string with the ``0x``/``0X`` prefix, at most 16 hex digits (64 bits), and at least one bit set.

sandbox.umask (string, optional)
    Description: Specifies the file mode creation mask (umask) applied to the component's process, as an octal string (e.g. ``"077"``). Permission bits set in the mask are removed from the files and directories the component creates.
    Constraint: Must be an octal string in the range ``"0"`` to ``"0777"``.
    Default: ``"077"``

.. _lm_conf_launch_manager_root_properties:

Launch manager root properties
------------------------------

The top-level configuration of the **Launch Manager** is structured into several distinct sections, each serving a specific purpose in defining the system's behavior and managed components. While reusable types provide the foundational building blocks, these root properties orchestrate their application to form a complete and functional configuration.

A significant portion of the configuration is dedicated to defining default behaviors and managing the primary entities:
* The ``defaults`` section allows users to establish system-wide default configuration parameters that can be inherited by components and **Run Targets**, thereby reducing repetitive configurations.
* The ``components`` section defines the specific software components managed by the **Launch Manager**, with each component leveraging the ``component_properties`` and ``deployment_config`` reusable types to detail its characteristics and operational environment.
* The ``run_targets`` section specifies all available **Run Targets**, where each **Run Target** is an instantiation of the ``run_target`` reusable type, grouping components into operational modes.

Beyond these core sections, two other properties govern the overall operation of the **Launch Manager**:
* The ``schema_version`` property ensures compatibility by indicating the schema version used for the configuration file.
* The ``launch_manager`` section contains the settings of the **Launch Manager** itself, which exist only once: the ``initial_run_target`` that the **Launch Manager** activates upon startup, the ``fallback_run_target`` that it activates when all other recovery attempts have been exhausted, the global ``alive_supervision`` settings for monitoring the processes it launches, and the number of ``worker_threads`` that start and stop components in parallel.

With this overview in mind, let us now examine each root configuration property in detail.

.. _lm_conf_schema_version_integer_required_:

schema_version (integer, required)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Description:**
  Specifies the schema version number that the **Launch Manager** uses to determine how to parse and validate this configuration file.
**Allowed Value:**
  ``4``

.. _lm_conf_defaults_object_optional_:

defaults (object, optional)
^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Description:**
  Defines default configuration values that components and **Run Targets** inherit unless they provide their own overriding values. Settings specified here apply globally to all components and **Run Targets**, reducing redundant configurations.

**Properties:**

component_properties (object, optional)
    Description: Defines default component property values applied to all components unless overridden in individual component definitions.
    Reference: This property refers to the ``component_properties`` reusable type defined in this schema.

deployment_config (object, optional)
    Description: Defines default deployment configuration values applied to all components unless overridden in individual component definitions.
    Reference: This property refers to the ``deployment_config`` reusable type defined in this schema.

run_target (object, optional)
    Description: Defines default **Run Target** configuration values applied to all **Run Targets** unless overridden in individual **Run Target** definitions.
    Reference: This property refers to the ``run_target`` reusable type defined in this schema.

The settings in the ``launch_manager`` section are configured only once, so they have no user-defined defaults.
The only exception is ``launch_manager.fallback_run_target.transition_timeout_ms``, which falls back to ``defaults.run_target.transition_timeout_ms``.

.. _lm_conf_components_object_optional_:

components (object, optional)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Description:**
  Defines the software components managed by the **Launch Manager**. Each property name within this object serves as a unique identifier for a component, and its corresponding value contains the component's specific configuration.

**Pattern Properties:** Keys must be valid identifiers (alphanumeric characters, underscores, and hyphens).

Component Definition (object)
    Description: Defines an individual component's configuration properties and deployment settings.

Component Definition.description (string, optional)
    Description: Specifies a human-readable description of the component's purpose.

Component Definition.component_properties (object, optional)
    Description: Defines specific component properties for this component. Any properties not explicitly specified here are inherited from ``defaults.component_properties``.
    Reference: This property refers to the ``component_properties`` reusable type defined in this schema.

Component Definition.deployment_config (object, optional)
    Description: Defines deployment configuration for this component. Any properties not explicitly specified here are inherited from ``defaults.deployment_config``.
    Reference: This property refers to the ``deployment_config`` reusable type defined in this schema.

.. _lm_conf_run_targets_object_optional_:

run_targets (object, optional)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Description:**
  Defines the **Run Targets** that represent different operational modes of the system. Each property name within this object serves as a unique identifier for a **Run Target**, and its corresponding value contains the **Run Target's** specific configuration.

**Pattern Properties:** Keys must be valid identifiers (alphanumeric characters, underscores, and hyphens).

Run Target Definition (object)
    Description: Defines an individual **Run Target's** configuration, specifying the components and dependencies that constitute a particular operational mode.
    Reference: This property refers to the ``run_target`` reusable type defined in this schema.

The name "Off" is reserved for a special **Run Target** that represents the system's shutdown state.
If a **Run Target** with this name is configured explicitly, the **Launch Manager** transitions to this **Run Target** when receiving a SIGTERM signal.
If not configured explicitly, the **Launch Manager** automatically creates a default **Run Target** named "Off" with no dependencies.

.. _lm_conf_launch_manager_object_required_:

launch_manager (object, required)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Description:**
  Defines the settings of the **Launch Manager** itself. These settings exist only once per configuration, so they are not part of the ``defaults`` section.

**Properties:**

initial_run_target (string, required)
    Description: Specifies the name of the **Run Target** that the **Launch Manager** activates during its startup sequence. This name must precisely match a **Run Target** defined within the ``run_targets`` section.

fallback_run_target (object, required)
    Description: Defines the fallback **Run Target** configuration. The **Launch Manager** activates this **Run Target** when all recovery attempts for other **Run Targets** have been exhausted. This specific **Run Target** does not include a ``recovery_action`` property, as it represents the final state; if its activation also fails, the external watchdog is triggered.

fallback_run_target.description (string, optional)
    Description: Specifies a human-readable description of the fallback **Run Target**.

fallback_run_target.depends_on (array of strings, required)
    Description: Specifies the names of components and **Run Targets** that must be activated when this fallback **Run Target** is activated.
    Items: Each item is a string specifying the name of a component or **Run Target** upon which this **Run Target** depends.

fallback_run_target.transition_timeout_ms (integer, optional)
    Description: Specifies the time limit, in milliseconds, for the **Run Target** transition. If this limit is exceeded, the transition is considered failed. If not set, ``defaults.run_target.transition_timeout_ms`` applies, and otherwise the S-CORE standard default for **Run Targets**.
    Constraint: Must be greater than 0.

alive_supervision (object, optional)
    Description: Defines the global settings of the alive supervision.

alive_supervision.enabled (boolean, optional)
    Description: Global switch of the alive supervision. ``false`` turns off the alive supervision of all components, whatever they configure in ``component_properties.alive_supervision``. The rules for the alive supervision of each component are still validated, so a configuration stays valid when the switch is turned on again.
    With the switch off, the processes of components that enable their alive supervision keep working unchanged: their ``score::mw::lifecycle::Alive`` instances log a warning and ignore the alive notifications.
    Default: ``true``

alive_supervision.evaluation_cycle_ms (integer, optional)
    Description: Specifies the length, in milliseconds, of the time window used by the **Launch Manager** to assess incoming alive supervision reports from components.
    Constraint: Must be greater than 0.
    Default: ``500``

worker_threads (integer, optional)
    Description: Specifies the number of worker threads of the **Launch Manager**, i.e. how many components it can start or stop in parallel. A worker thread stays blocked until its component is ready, so this value limits how many components can wait for their ready condition at the same time.
    Constraint: Must be between 4 and 64.

.. _lm_conf_default_values:

Default values
==============

The **Launch Manager** configuration extensively utilizes the concept of default values to streamline the configuration process and simplify initial setup. The fundamental principle is that even if a specific configuration value is not explicitly provided by the user, a default value will always be applied, ensuring a complete and valid configuration.

To achieve this robust defaulting mechanism, the **Launch Manager** employs two distinct levels of default values:

1. **User-Defined Defaults:** These are specified within the ``defaults`` section of the **Launch Manager** configuration. Users can define a set of configuration options here, which will be applied if those options are not provided at a more specific level within the configuration (e.g., within an individual component or a **Run Target**). The settings in the ``launch_manager`` section have no user-defined defaults, except ``fallback_run_target.transition_timeout_ms``, which falls back to ``defaults.run_target.transition_timeout_ms``.
2. **S-CORE Standard Defaults:** These represent a second tier of default values, provided by the S-CORE standard itself. The purpose of these defaults is to ensure a valid configuration value is available even if an option is entirely absent from both its specific definition and the user-defined ``defaults`` section.

The S-CORE standard defaults are particularly beneficial during the development phase. They allow developers to concentrate on core tasks without needing to meticulously define every configuration option, as a functional default is guaranteed.

.. _lm_conf_s_core_standard_defaults:

S-CORE standard defaults
------------------------

The **Launch Manager** guarantees the availability of these specific default values, which are applied when no corresponding configuration is found in the explicit definition of a property (e.g., within a component's ``deployment_config``, a **Run Target's** settings, or the ``launch_manager`` section) or within the user-defined ``defaults`` section.

The full, canonical definitions for these S-CORE standard defaults are provided in separate JSON files, shown below:

launch_manager
  Defines default values for the optional settings in the ``launch_manager`` section, such as ``alive_supervision`` and ``worker_threads``.

  .. dropdown:: launch_manager_defaults.json

     .. literalinclude:: default_values/launch_manager_defaults.json
        :language: json

run_target
  Defines default values for ``run_target`` properties, including the basic structure, behavior, and recovery actions for a **Run Target**.

  .. dropdown:: run_target_defaults.json

     .. literalinclude:: default_values/run_target_defaults.json
        :language: json

component_properties
  Defines default values for ``component_properties``, which specify fundamental characteristics and operational parameters for individual components.

  .. dropdown:: component_properties_defaults.json

     .. literalinclude:: default_values/component_properties_defaults.json
        :language: json

deployment_config
  Defines default values for ``deployment_config``, covering aspects of how a component is deployed and managed, such as resource limits and recovery.

  .. dropdown:: deployment_config_defaults.json

     .. literalinclude:: default_values/deployment_config_defaults.json
        :language: json

fallback_run_target
  The ``fallback_run_target`` is a critical configuration option within the **Launch Manager**.

  While the S-CORE standard does not currently provide an official default JSON configuration for ``fallback_run_target``, its behavior when unconfigured is important to understand.

  If ``fallback_run_target`` is not explicitly configured by the user, the Bazel target responsible for generating configuration files will create a **Run Target** that does not depend on any component. In this specific scenario, the ``fallback_run_target`` will effectively cause all components to shut down, with the exception of the **Launch Manager** itself. Understanding this default behavior is crucial for ensuring the desired system state during operation.

.. _lm_conf_inheritance_of_default_values:

Inheritance of default values
-----------------------------

Given that the **Launch Manager** supports multiple levels of default values, specific rules govern their inheritance and application. The inheritance order is straightforward:

1. If a configuration value is not explicitly specified at a specific location (e.g., within an individual component's definition or a **Run Target's** definition), the **Launch Manager** will first attempt to use the corresponding value from the user-defined ``defaults`` section. Settings in the ``launch_manager`` section skip this step, except ``fallback_run_target.transition_timeout_ms``, which uses ``defaults.run_target.transition_timeout_ms``.
2. If the value is also not specified within the user-defined ``defaults`` section, then the **Launch Manager** will apply the S-CORE standard default value for that option.

Blocks are merged field by field, so a component inherits every field it does not configure itself. The following
exceptions apply:

* ``binary_name`` and ``role`` are never set by defaults. ``binary_name`` decides whether a component has a process, and
  ``role`` identifies one specific component.
* ``ready_condition`` and ``recovery_action`` are replaced as a whole, never merged.
* Defaults which only apply to a process are ignored for a component without ``binary_name``, see
  :ref:`lm_conf_components_without_a_process`.
