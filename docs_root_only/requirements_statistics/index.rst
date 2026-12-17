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

.. _lifecycle_requirements_statistics:

Requirements Statistics
=======================

This page shows how far the valid Lifecycle requirements are implemented and verified:
the feature requirements of :need:`feat__lifecycle` and the component requirements of
the :need:`comp__health_monitor` and the :need:`comp__lifecycle_launch_manager`.
It is generated from the traceability links of the documentation build:

- **Implementation:** a ``req-Id:`` tag in the source code links a requirement to the code
  that implements it. The file extension decides the language: C and C++ sources and
  headers count as C++, ``.rs`` files as Rust. The Health Monitor is implemented in both
  languages, the Launch Manager in C++.
- **Verification:** a test links a requirement through its ``FullyVerifies`` or
  ``PartiallyVerifies`` property. A requirement is *verified* when at least one test fully
  verifies it, *partly verified* when tests verify it only partially, as in the
  :need:`mod_vrep__lifecycle__report`. The results come from the test reports of the build,
  which in CI are those of the tests on x86_64 Linux.

The charts show the count and the share of every segment and the total on the right.

Traceability Matrix
-------------------

Every valid requirement with the number of its links of each kind: first the feature
requirements, then those of the Health Monitor and of the Launch Manager.

- *C++ code*, *Rust code*: ``req-Id:`` tags in C++ or Rust sources. *n/a* where the
  component has no implementation in that language. Feature requirements are implemented
  through their component requirements.
- *C++ tests*, *Rust tests*: tests in C++ or Rust files, e.g. the GoogleTest unit tests.
- *Integration tests*: the tests in ``tests/integration`` and the implementations they run
  against: C++ or Rust for the Health Monitor, C++ for the Launch Manager.
- *Other tests*: the remaining tests, e.g. the Python tests of the configuration mapping
  script.

The lists above the table filter the requirements by group, verification state or links,
for example *Without C++ code* or *With Integration tests*. A column marked *n/a* for a
requirement matches neither *With* nor *Without*. The table can be searched and sorted,
shows 25 requirements per page, and *Columns* chooses the columns to show. Click the
title bar to hide or show the table.

.. dropdown:: Requirements and their links
   :open:
   :animate: fade-in

   .. requirements-traceability-table::

Implementation
--------------

The requirements with a code link in green, those without one in red.

.. score-report-bars:: Code links

   .. score-report-bar:: Health Monitor C++
      :labels: linked, not linked
      :colors: #37a12d, #ca2828
      :filter-func: requirements_statistics.code_bar(health_monitor, cpp)

   .. score-report-bar:: Health Monitor Rust
      :labels: linked, not linked
      :colors: #37a12d, #ca2828
      :filter-func: requirements_statistics.code_bar(health_monitor, rust)

   .. score-report-bar:: Launch Manager C++
      :labels: linked, not linked
      :colors: #37a12d, #ca2828
      :filter-func: requirements_statistics.code_bar(launch_manager, cpp)

C++
^^^

.. dropdown:: Show the requirements and their code links
   :animate: fade-in

   .. needtable::
      :filter-func: requirements_statistics.implementation_needs(cpp)
      :columns: id;title;satisfied_by as "Component";source_code_link as "Code links"
      :style: datatables

Rust
^^^^

.. dropdown:: Show the requirements and their code links
   :animate: fade-in

   .. needtable::
      :filter-func: requirements_statistics.implementation_needs(rust)
      :columns: id;title;satisfied_by as "Component";source_code_link as "Code links"
      :style: datatables

Verification
------------

The verified requirements in green, the partly verified ones in yellow and those without
a test in red.

.. score-report-bars:: Verification

   .. score-report-bar:: Feature requirements
      :labels: verified, partly verified, not verified
      :colors: #37a12d, #f0a500, #ca2828
      :filter-func: requirements_statistics.verification_bar(feature)

   .. score-report-bar:: Health Monitor
      :labels: verified, partly verified, not verified
      :colors: #37a12d, #f0a500, #ca2828
      :filter-func: requirements_statistics.verification_bar(health_monitor)

   .. score-report-bar:: Launch Manager
      :labels: verified, partly verified, not verified
      :colors: #37a12d, #f0a500, #ca2828
      :filter-func: requirements_statistics.verification_bar(launch_manager)

The tables list the tests of every requirement with their results. The traceability
matrix shows the verification state and the implementations the tests exercise.

Feature Requirements
^^^^^^^^^^^^^^^^^^^^

.. dropdown:: Show the feature requirements and their tests
   :animate: fade-in

   .. needtable::
      :filter-func: requirements_statistics.scope_needs(feature)
      :columns: id;title;testlink as "Tests"
      :style: datatables

Health Monitor
^^^^^^^^^^^^^^

.. dropdown:: Show the Health Monitor requirements and their tests
   :animate: fade-in

   .. needtable::
      :filter-func: requirements_statistics.scope_needs(health_monitor)
      :columns: id;title;testlink as "Tests"
      :style: datatables

Launch Manager
^^^^^^^^^^^^^^

.. dropdown:: Show the Launch Manager requirements and their tests
   :animate: fade-in

   .. needtable::
      :filter-func: requirements_statistics.scope_needs(launch_manager)
      :columns: id;title;testlink as "Tests"
      :style: datatables

Test Results
------------

The results of all tests that verify at least one of the requirements above: passed in
green, failed in red, skipped or disabled in grey.

.. score-report-bars:: Test results

   .. score-report-bar:: Linked tests
      :labels: passed, failed, skipped
      :colors: #37a12d, #ca2828, #6c757d
      :filter-func: requirements_statistics.test_results_bar

Failed Tests
^^^^^^^^^^^^

*This table should be empty: all tests must pass before a pull request is merged.*

.. needtable::
   :filter-func: requirements_statistics.linked_tests(failed)
   :columns: name as "Test";file as "File";fully_verifies as "Fully verifies";partially_verifies as "Partially verifies";test_type as "Test type"
   :style: table

Skipped and Disabled Tests
^^^^^^^^^^^^^^^^^^^^^^^^^^

.. dropdown:: Show the skipped and disabled tests
   :animate: fade-in

   .. needtable::
      :filter-func: requirements_statistics.linked_tests(skipped)
      :columns: name as "Test";file as "File";fully_verifies as "Fully verifies";partially_verifies as "Partially verifies";test_type as "Test type"
      :style: datatables
