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

.. _hm_rust_api_migration:

Rust API Migration
******************

Scope
=====

This page maps the old Rust health monitor API to the new one.
Both are in crate ``health_monitoring_lib``.
The old API is the API of release v0.12.0 and earlier.
The new API follows the shape of the C++ API in ``score::health_monitor``: one error code type, tag views and owned tags, and the C++ names.
The behaviour does not change, except that ``HealthMonitorBuilder::build()`` rejects some configurations that the old API accepted.
It rejects zero cycles, repeated monitor, deadline or state tags, and deadline monitors without deadlines.
It also rejects cycles and ranges that are not whole milliseconds or do not fit the Rust types.
``HealthMonitor::start()`` returns an error where the old API panicked.
A failed call can be repeated.
For some conditions the Rust API returns a different error code than the C++ API.
The build targets, the Cargo package and the crate name stay the same.

Imports
=======

.. list-table::
   :header-rows: 1

   * - Old
     - New
   * - ``HealthMonitorError``
     - ``ErrorCode``
   * - ``deadline::DeadlineMonitorError``, ``deadline::DeadlineError``
     - ``ErrorCode``
   * - ``logic::LogicEvaluationError``
     - ``ErrorCode``
   * - ``MonitorTag``, ``DeadlineTag``, ``StateTag``
     - ``MonitorTag``, ``DeadlineTag``, ``StateTag`` (owned), ``MonitorTagView``, ``DeadlineTagView``, ``StateTagView``, ``BasicMonitorTag``, ``BasicDeadlineTag``, ``BasicStateTag``
   * - None
     - ``deadline::Deadline``

The monitor and builder types stay in the ``deadline``, ``heartbeat`` and ``logic`` modules.

Return types
============

.. list-table::
   :header-rows: 1

   * - Old
     - New
   * - ``Option<M>`` from the monitor getters
     - ``Result<M, ErrorCode>``
   * - ``()`` from ``HealthMonitor::start()``, which panics on failure
     - ``Result<(), ErrorCode>``
   * - ``Result<T, HealthMonitorError>``, ``Result<T, DeadlineMonitorError>``, ``Result<T, DeadlineError>``, ``Result<T, LogicEvaluationError>``
     - ``Result<T, ErrorCode>``

HealthMonitorBuilder
====================

.. list-table::
   :header-rows: 1

   * - Old
     - New
     - Notes
   * - ``HealthMonitorBuilder::new()``
     - ``HealthMonitorBuilder::new()``
     - Unchanged.
   * - ``HealthMonitorBuilder::default()``
     - ``HealthMonitorBuilder::default()``
     - The old value is derived, with zero cycles. The new value equals ``new()``, as C++ ``HealthMonitorBuilder{}``.
   * - ``add_deadline_monitor(self, MonitorTag, DeadlineMonitorBuilder)``
     - ``add_deadline_monitor<'a>(self, impl Into<MonitorTagView<'a>>, DeadlineMonitorBuilder)``
     - Takes ``"name"``, a view or ``&tag``. The builder keeps a copy of the text.
   * - ``add_heartbeat_monitor(self, MonitorTag, HeartbeatMonitorBuilder)``
     - ``add_heartbeat_monitor<'a>(self, impl Into<MonitorTagView<'a>>, HeartbeatMonitorBuilder)``
     - The same as ``add_deadline_monitor``.
   * - ``add_logic_monitor(self, MonitorTag, LogicMonitorBuilder)``
     - ``add_logic_monitor<'a>(self, impl Into<MonitorTagView<'a>>, LogicMonitorBuilder)``
     - The same as ``add_deadline_monitor``.
   * - ``with_supervisor_api_cycle(self, Duration)``
     - ``with_supervisor_api_cycle(self, Duration)``
     - Unchanged. The default stays 500 ms.
   * - ``with_internal_processing_cycle(self, Duration)``
     - ``with_internal_processing_cycle(self, Duration)``
     - Unchanged. The default stays 100 ms.
   * - ``thread_parameters(self, ThreadParameters)``
     - ``with_thread_parameters(self, ThreadParameters)``
     - Renamed, as C++ ``WithThreadParameters()``. The type stays baselibs ``thread::ThreadParameters``.
   * - ``build(self) -> Result<HealthMonitor, HealthMonitorError>``
     - ``build(self) -> Result<HealthMonitor, ErrorCode>``
     - See the error mapping.

HealthMonitor
=============

.. list-table::
   :header-rows: 1

   * - Old
     - New
     - Notes
   * - ``get_deadline_monitor(&mut self, MonitorTag) -> Option<DeadlineMonitor>``
     - ``get_deadline_monitor<'a>(&mut self, impl Into<MonitorTagView<'a>>) -> Result<DeadlineMonitor, ErrorCode>``
     - Returns ``UnknownTag``, ``AlreadyTaken`` or ``AlreadyStarted`` where the old call returns ``None``.
   * - ``get_heartbeat_monitor(&mut self, MonitorTag) -> Option<HeartbeatMonitor>``
     - ``get_heartbeat_monitor<'a>(&mut self, impl Into<MonitorTagView<'a>>) -> Result<HeartbeatMonitor, ErrorCode>``
     - The same as ``get_deadline_monitor``.
   * - ``get_logic_monitor(&mut self, MonitorTag) -> Option<LogicMonitor>``
     - ``get_logic_monitor<'a>(&mut self, impl Into<MonitorTagView<'a>>) -> Result<LogicMonitor, ErrorCode>``
     - The same as ``get_deadline_monitor``.
   * - ``start(&mut self)``
     - ``start(&mut self) -> Result<(), ErrorCode>``
     - The old call panics if a monitor is not taken. The new call returns ``NotTaken`` or ``AlreadyStarted``.

Deadline monitor
================

.. list-table::
   :header-rows: 1

   * - Old
     - New
     - Notes
   * - ``DeadlineMonitorBuilder::new()``
     - ``DeadlineMonitorBuilder::new()``
     - Unchanged.
   * - ``add_deadline(self, DeadlineTag, TimeRange)``
     - ``add_deadline<'a>(self, impl Into<DeadlineTagView<'a>>, TimeRange)``
     - The builder keeps a copy of the text.
   * - ``DeadlineMonitor::get_deadline(&self, DeadlineTag) -> Result<Deadline, DeadlineMonitorError>``
     - ``DeadlineMonitor::get_deadline<'a>(&self, impl Into<DeadlineTagView<'a>>) -> Result<Deadline, ErrorCode>``
     - The crate exports ``Deadline``, so code can name it.
   * - ``Deadline::start(&mut self) -> Result<DeadlineHandle<'_>, DeadlineError>``
     - ``Deadline::start(&mut self) -> Result<DeadlineHandle<'_>, ErrorCode>``
     -
   * - ``DeadlineHandle::stop(self)``
     - ``DeadlineHandle::stop(self)``
     - Unchanged. Dropping the handle also stops the deadline.
   * - None
     - ``DeadlineMonitor::tag(&self) -> MonitorTagView<'_>``
     - As C++ ``GetTag()``. The view refers to the copy of the monitor tag in the monitor.

Heartbeat monitor
=================

.. list-table::
   :header-rows: 1

   * - Old
     - New
     - Notes
   * - ``HeartbeatMonitorBuilder::new(TimeRange)``
     - ``HeartbeatMonitorBuilder::new(TimeRange)``
     - Unchanged.
   * - ``HeartbeatMonitor::heartbeat(&self)``
     - ``HeartbeatMonitor::heartbeat(&self)``
     - Unchanged.
   * - None
     - ``HeartbeatMonitor::tag(&self) -> MonitorTagView<'_>``
     - As C++ ``GetTag()``.

Logic monitor
=============

.. list-table::
   :header-rows: 1

   * - Old
     - New
     - Notes
   * - ``LogicMonitorBuilder::new(StateTag)``
     - ``LogicMonitorBuilder::new<'a>(impl Into<StateTagView<'a>>)``
     - The builder keeps a copy of the text.
   * - ``add_state(self, StateTag, &[StateTag])``
     - ``add_state<'a>(self, impl Into<StateTagView<'a>>, &[StateTagView<'_>])``
     - The builder keeps a copy of each tag. The allowed targets are views, for example ``&[StateTagView::new("b")]``.
   * - ``LogicMonitor::transition(&self, StateTag) -> Result<StateTag, LogicEvaluationError>``
     - ``LogicMonitor::transition<'a>(&self, impl Into<StateTagView<'a>>) -> Result<StateTagView<'_>, ErrorCode>``
     - The result borrows the copy of the state tag in the monitor.
   * - ``LogicMonitor::state(&self) -> Result<StateTag, LogicEvaluationError>``
     - ``LogicMonitor::state(&self) -> Result<StateTagView<'_>, ErrorCode>``
     - The result borrows the copy of the state tag in the monitor.
   * - None
     - ``LogicMonitor::tag(&self) -> MonitorTagView<'_>``
     - As C++ ``GetTag()``.

Tags
====

Each kind of tag has a view type and an owned type.
A parameter that takes a monitor tag has the type ``impl Into<MonitorTagView<'a>>``, and the same applies to the other kinds.
A ``&str``, a view and a reference to an owned tag all convert to a view.
Views and owned tags of one kind compare and hash by text, with each other too.

.. list-table::
   :header-rows: 1

   * - Old
     - New
     - Notes
   * - ``MonitorTag``, ``Copy``, a pointer and a length
     - ``MonitorTagView<'a>``
     - ``Copy``, with C layout. It refers to text that it does not own. The text must outlive ``'a``.
   * - None
     - ``BasicMonitorTag<A: BasicAllocator = HeapAllocator>``
     - Owns a copy of its text in a baselibs ``FixedCapacityStringIn<A>``. Not ``Clone``, because a copy allocates.
   * - None
     - ``MonitorTag = BasicMonitorTag<HeapAllocator>``
     - The owned tag on the heap.
   * - ``DeadlineTag``, ``StateTag``
     - ``DeadlineTagView``, ``BasicDeadlineTag``, ``DeadlineTag`` and ``StateTagView``, ``BasicStateTag``, ``StateTag``
     - The same as the monitor tag types.
   * - ``const fn MonitorTag::new(&str)``
     - ``const fn MonitorTagView::new(&'a str)``
     - The old tag keeps the pointer of any ``&str``, so it can dangle. The view borrows the text. A constant is ``const TAG: MonitorTagView<'static> = MonitorTagView::new("monitor");``.
   * - ``From<&str>``, ``From<String>`` for ``MonitorTag``
     - ``From<&'a str>`` and ``From<&'a BasicMonitorTag<A>>`` for ``MonitorTagView<'a>``
     - The old conversions leak a copy of the text. Pass a ``String`` as ``name.as_str()``.
   * - None
     - ``MonitorTag::new<'a>(impl Into<MonitorTagView<'a>>)``, ``BasicMonitorTag::new_in(text, allocator)``
     - Copies the text. ``MonitorTag::new(&other)`` copies a tag. An allocation failure panics.
   * - None
     - ``view(&self)``, ``as_str(&self)``
     - ``view()`` and ``as_str()`` borrow the text of the tag. ``MonitorTagView::as_str()`` returns the text that the view refers to.

TimeRange
=========

.. list-table::
   :header-rows: 1

   * - Old
     - New
     - Notes
   * - ``TimeRange::new(Duration, Duration) -> TimeRange``
     - ``TimeRange::from_range(Duration, Duration) -> Result<TimeRange, ErrorCode>``
     - ``new`` panics if ``min > max``. It is still available, but deprecated. ``from_range`` returns ``ErrorCode::InvalidArgument`` instead.
   * - ``pub min: Duration``, ``pub max: Duration``
     - ``min(&self) -> Duration``, ``max(&self) -> Duration``
     - The fields are private. The getters match C++ ``Min()`` and ``Max()``.
   * - ``TimeRange::from_interval(Duration, TimeRange) -> TimeRange``
     - ``TimeRange::from_interval(Duration, TimeRange) -> Result<TimeRange, ErrorCode>``
     - The old function panics if the interval is smaller than the tolerance minimum. The new function returns ``ErrorCode::InvalidArgument``, also if the upper bound overflows. C++ has no counterpart.

Error mapping
=============

One ``ErrorCode`` replaces the four old error types.
Its values and messages are the ones of the C++ ``ErrorCode``.
One old value can map to more than one new code, so the table lists each call.

.. list-table::
   :header-rows: 1

   * - Call
     - Condition
     - Old
     - New ``ErrorCode``
   * - ``HealthMonitorBuilder::build()``
     - The supervisor cycle is not a multiple of the internal cycle
     - ``HealthMonitorError::InvalidArgument``
     - ``InvalidArgument``
   * - ``HealthMonitorBuilder::build()``
     - The builder has no monitor
     - ``HealthMonitorError::WrongState``
     - ``NoMonitors``
   * - ``HealthMonitorBuilder::build()``
     - The heartbeat minimum is at most half the internal cycle
     - ``HealthMonitorError::InvalidArgument``
     - ``InvalidArgument``
   * - ``HealthMonitorBuilder::build()``
     - A logic monitor has no states
     - ``HealthMonitorError::WrongState``
     - ``InvalidArgument``
   * - ``HealthMonitorBuilder::build()``
     - A transition target or the initial state is not a state of the logic monitor
     - ``HealthMonitorError::InvalidArgument``
     - ``InvalidArgument``
   * - ``HealthMonitor::get_*_monitor()``
     - No monitor of this kind has the tag
     - ``None``
     - ``UnknownTag``
   * - ``HealthMonitor::get_*_monitor()``
     - The monitor was already taken
     - ``None``
     - ``AlreadyTaken``
   * - ``HealthMonitor::get_*_monitor()``
     - The health monitor was started
     - ``None``
     - ``AlreadyStarted``
   * - ``HealthMonitor::start()``
     - A monitor was not taken
     - Panic
     - ``NotTaken``
   * - ``HealthMonitor::start()``
     - The health monitor was already started
     - Panic
     - ``AlreadyStarted``
   * - ``HealthMonitor::start()``
     - The supervisor cannot be reached (``IDENTIFIER`` is not set or the alive interface does not initialize)
     - Panic
     - ``SupervisorUnavailable``
   * - ``DeadlineMonitor::get_deadline()``
     - No deadline has the tag
     - ``DeadlineMonitorError::DeadlineNotFound``
     - ``UnknownTag``
   * - ``DeadlineMonitor::get_deadline()``
     - A ``Deadline`` for the tag exists
     - ``DeadlineMonitorError::DeadlineInUse``
     - ``AlreadyTaken``
   * - ``Deadline::start()``
     - The deadline missed its range earlier
     - ``DeadlineError::DeadlineAlreadyFailed``
     - ``DeadlineFailed``
   * - ``LogicMonitor::transition()``
     - The current state does not allow the target
     - ``LogicEvaluationError::InvalidTransition``
     - ``InvalidTransition``
   * - ``LogicMonitor::transition()``, ``LogicMonitor::state()``
     - An earlier transition failed
     - ``LogicEvaluationError::InvalidState``
     - ``InvalidState``

To check an error, compare it with an ``ErrorCode`` value, for example ``matches!(result, Err(ErrorCode::AlreadyTaken))``.
``ErrorCode::message()``, ``Display`` and ``core::error::Error`` give the C++ message.
The Rust API never returns ``DeadlineRunning``.

C interface
===========

The C interface of ``health_monitoring_lib_ffi`` keeps its functions.
Its ``FFICode`` values are now the values of the C++ ``ErrorCode``.
``Success`` is 0 and ``NullParameter`` is 12.

.. list-table::
   :header-rows: 1

   * - Old
     - New
     - Notes
   * - ``const MonitorTag*``, ``const DeadlineTag*``, ``const StateTag*`` parameters
     - ``const MonitorTagView*``, ``const DeadlineTagView*``, ``const StateTagView*``
     - The same layout: a pointer and a length. The text is valid UTF-8, its pointer is not null, and it outlives the call. The callee copies the text it keeps.
   * - ``logic_monitor_state(handle, StateTag*)``
     - ``logic_monitor_state(handle, StateTagView*)``
     - The view refers to the state tag in the monitor and is valid until ``logic_monitor_destroy()``.

The old codes are those of release v0.12.0.
The return codes change as follows.

.. list-table::
   :header-rows: 1

   * - Function
     - Condition
     - Old
     - New
   * - Every function
     - A pointer parameter is null
     - ``NullParameter`` (1)
     - ``NullParameter`` (12)
   * - ``health_monitor_get_*_monitor()``
     - No monitor of this kind has the tag
     - ``NotFound`` (2)
     - ``UnknownTag`` (1)
   * - ``health_monitor_get_*_monitor()``
     - The monitor was already taken
     - ``NotFound`` (2)
     - ``AlreadyTaken`` (2)
   * - ``health_monitor_get_*_monitor()``
     - The health monitor was started
     - ``NotFound`` (2)
     - ``AlreadyStarted`` (4)
   * - ``deadline_monitor_get_deadline()``
     - No deadline has the tag
     - ``NotFound`` (2)
     - ``UnknownTag`` (1)
   * - ``deadline_monitor_get_deadline()``
     - A deadline for the tag exists
     - ``AlreadyExists`` (3)
     - ``AlreadyTaken`` (2)
   * - ``heartbeat_monitor_builder_create()``, ``deadline_monitor_builder_add_deadline()``, ``thread_parameters_scheduler_parameters()``
     - An argument is invalid
     - ``InvalidArgument`` (4)
     - ``InvalidArgument`` (6)
   * - ``health_monitor_builder_build()``
     - The configuration is invalid
     - ``InvalidArgument`` (4)
     - ``InvalidArgument`` (6)
   * - ``health_monitor_builder_build()``
     - No monitor was added
     - ``WrongState`` (5)
     - ``NoMonitors`` (5)
   * - ``health_monitor_builder_build()``
     - A logic monitor has no states
     - ``WrongState`` (5)
     - ``InvalidArgument`` (6)
   * - ``health_monitor_start()``
     - A monitor was not taken
     - ``WrongState`` (5)
     - ``NotTaken`` (3)
   * - ``health_monitor_start()``
     - The health monitor was already started
     - ``WrongState`` (5)
     - ``AlreadyStarted`` (4)
   * - ``health_monitor_start()``
     - The supervisor cannot be reached
     - Panic
     - ``SupervisorUnavailable`` (11)
   * - ``deadline_start()``
     - The deadline runs or missed its range earlier
     - ``Failed`` (6)
     - ``DeadlineFailed`` (8)
   * - ``logic_monitor_transition()``
     - The current state does not allow the target
     - ``Failed`` (6)
     - ``InvalidTransition`` (9)
   * - ``logic_monitor_transition()``, ``logic_monitor_state()``
     - An earlier transition failed
     - ``Failed`` (6)
     - ``InvalidState`` (10)

Differences from the C++ API
============================

The Rust API returns owned values where the C++ API returns ``Taken<T>``.
The Rust API has no mocks.
If the system rejects the thread parameters, baselibs ``thread`` panics.
The C++ ``Build()`` returns ``kInvalidArgument`` instead.
``build()`` checks what the C++ ``Build()`` checks, in the same order, except the thread parameters and the C++ cycle limit.
A Rust ``Duration`` can hold parts of a millisecond, so ``build()`` also rejects cycles and ranges that are not whole milliseconds.

Example
=======

Old code, shortened from ``examples/rust_health_monitor_supervised_app/src/main.rs`` in release v0.12.0:

.. code-block:: rust

   use health_monitoring_lib::*;

   let mut builder = deadline::DeadlineMonitorBuilder::new();
   builder = builder.add_deadline(
       DeadlineTag::from("deadline1"),
       TimeRange::new(Duration::from_millis(50), Duration::from_millis(args.deadline_max)),
   );

   let mut hm = HealthMonitorBuilder::new()
       .add_deadline_monitor(MonitorTag::from("mon1"), builder)
       .with_supervisor_api_cycle(Duration::from_millis(50))
       .with_internal_processing_cycle(Duration::from_millis(50))
       .build()
       .expect("Failed to build health monitor");

   let mon = hm
       .get_deadline_monitor(MonitorTag::from("mon1"))
       .expect("Failed to get monitor");

   hm.start();

   let mut deadline = mon
       .get_deadline(DeadlineTag::from("deadline1"))
       .expect("Failed to get deadline");
   let _res = deadline.start();

New code, shortened from the same file:

.. code-block:: rust

   use health_monitoring_lib::*;

   let mut builder = deadline::DeadlineMonitorBuilder::new();
   builder = builder.add_deadline(
       "deadline1",
       TimeRange::from_range(Duration::from_millis(50), Duration::from_millis(args.deadline_max))
           .expect("Invalid deadline range"),
   );

   let mut hm = HealthMonitorBuilder::new()
       .add_deadline_monitor("mon1", builder)
       .with_supervisor_api_cycle(Duration::from_millis(50))
       .with_internal_processing_cycle(Duration::from_millis(50))
       .build()
       .expect("Failed to build health monitor");

   let mon = hm.get_deadline_monitor("mon1").expect("Failed to get monitor");

   hm.start().expect("Failed to start health monitor");

   let mut deadline = mon.get_deadline("deadline1").expect("Failed to get deadline");
   let _res = deadline.start();

The example calls ``expect()``, which panics on an error.
Production code matches on the ``ErrorCode``.
