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

.. _user_manual:

Lifecycle User Manual
=====================

.. document:: Lifecycle User Manual
   :id: doc__lifecycle_user_manual
   :status: draft
   :version: 1
   :safety: QM
   :security: NO
   :realizes: wp__module_user_manual[version==1]


Overview
========

This user manual provides comprehensive guidance for using the Lifecycle module from an end customer perspective.
It covers installation, configuration, basic usage, and best practices for integrating this module
into your project.

The detailed product documentation of the Launch Manager (concepts, configuration, integration, examples and
known limitations) can be found in the :ref:`Launch Manager user guide <lm_user_guide>`.

For build and test of the module itself, please refer to the :ref:`lifecycle-quick-start-building-testing`.

Environment Needs
=================

Basic needed software environment for the module development and usage:

* **C++**: C++17
* **Rust**: toolchain as defined in ``rust-toolchain.toml``
* **Build System**: Bazel as defined in ``.bazelversion``
* **Operating Systems**: Linux, QNX

Dependencies
------------

The module depends on the following S-CORE modules, which are consumed through Bazel:

* ``score_baselibs``: common base libraries (for example ``score::Result`` and ``span``).
* ``score_communication``: ``mw::com``, used for the communication between the State Manager and the Launch Manager
  (see :ref:`lm_integration`).
* ``score_logging``: ``mw::log``, used by the Launch Manager for logging.
* ``score_crates``: Rust crates used by the Rust parts of the module.

In addition, the module uses standard Bazel rule sets (for example ``rules_cc`` and ``rules_rust``) and
the S-CORE build and documentation tooling (``score_tooling`` and ``score_docs_as_code``).
The remaining dependencies are only needed for development, testing or documentation of the module itself.

The exact versions are defined in ``MODULE.bazel``.

Besides the Bazel modules, the module relies on the following platform and system dependencies:

* **C++ standard library**: provided by the toolchain of the target platform.
* **POSIX APIs**: the Launch Manager uses POSIX APIs, for example to spawn and terminate processes
  and for signal handling, so the target operating system must provide them.
* **QNX license**: development for QNX requires a suitable QNX license for QNX 8 (QNX Software Development Platform 8.0).


All S-CORE dependencies are open source (See the ``LICENSE`` file and the licenses of the respective modules).

Module Configuration Details
=============================

The configuration of the Launch Manager, including the configuration schema and the default values,
is described in :ref:`lm_config`.

Configuration Effects
---------------------

The Launch Manager is fully driven by its configuration: the configured processes, their dependencies and the
defined run targets determine which processes are started, in which order, and which state the system can
transition to. Changes to the configuration therefore change the runtime behavior of the system without any code changes.

A configuration is only taken into account after it has been generated and integrated into the image, as described in
:ref:`lm_integration`. Typical configurations and their outcomes are shown in :ref:`lm_config_examples`.

Examples
========

Configuration examples are described in :ref:`lm_config_examples`.
Example applications can be found in the ``examples/`` directory of the repository.

API Reference
=============

For complete and detailed API documentation and descriptions, refer to the API documentation in the ``api_description/`` directory.

Performance Considerations
==========================

This section covers performance characteristics, optimization strategies, and resource requirements.
Refer to the ``performance/`` directory for detailed performance guides and benchmarks.

Integration Guidelines
======================

Integrating with Your Project
------------------------------

1. Add the module to your Bazel workspace:

   .. code-block:: python

      # In your MODULE.bazel
      bazel_dep(name = "score_lifecycle", version = "<version>")

2. Generate the Launch Manager configuration and integrate it into your image as described in :ref:`lm_integration`.


Version History, Compatibility, and Troubleshooting
===================================================

For comprehensive information on the following topics, refer to :ref:`release_notes`:

* Version history and changes
* Compatibility notes and upgrade instructions
* Known issues and limitations
* Troubleshooting tips and solutions
* Security vulnerabilities (CVEs)

Safety and Security
===================

**Safety-Critical Usage**: If you are using this module in a safety-critical context,
please refer to :doc:`safety_manual` for detailed safety requirements and guidelines.

**Security Considerations**: For information about security aspects and requirements,
please refer to :doc:`security_manual`.

License
=======

This module is licensed under the Apache License Version 2.0.
See the LICENSE file in the repository for full license text.

Feedback and Contributions
==========================

Your feedback and contributions are welcome! Please report issues or suggestions through the
project's issue tracker or contribute directly to the repository.
