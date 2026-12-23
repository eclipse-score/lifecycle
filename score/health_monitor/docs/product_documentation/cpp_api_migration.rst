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

.. _hm_cpp_api_migration:

C++ API Migration
*****************

Scope
=====

This page maps the old C++ health monitor API to the new one.
The old API wraps the Rust core over FFI, in namespace ``score::mw::health`` with headers under ``score/mw/health/``.
The new API is a native C++ implementation, in namespace ``score::health_monitor`` with headers under ``score/health_monitor/``.
The old API is the API of release v0.11.0 and earlier.

Build targets
=============

.. list-table::
   :header-rows: 1

   * - Old
     - New
     - Notes
   * - ``//score/health_monitor:health_monitoring_cc``
     - ``//score/health_monitor:health_monitoring_cc``
     - The alias stays. It now points to ``//score/health_monitor/src/cpp:health_monitor`` instead of the FFI wrapper.
   * - ``//score/health_monitor/src/cpp:health_monitoring_cc_stub_supervisor``
     - ``--//score/health_monitor/src/cpp:supervisor_client=//score/health_monitor/src/cpp:stub_supervisor_client``
     - A ``label_flag`` selects the supervisor backend. The default is ``:alive_supervisor_client``.
   * - None
     - ``//score/health_monitor/src/cpp:supervisor_client_interface``
     - An external backend depends on it and defines ``SupervisorClient::Create()``.
   * - None
     - ``//score/health_monitor/src/cpp:mock``
     - Test-only gmock classes for application tests.
   * - ``@score_baselibs//score/log_rust/stdout_logger_cpp_init``
     - Not needed
     - The new implementation logs through ``mw::log``.
   * - Link of ``health_monitoring_lib_ffi`` (Rust)
     - Not needed
     - The C++ library has no Rust dependency.

Headers
=======

.. list-table::
   :header-rows: 1

   * - Old
     - New
   * - ``score/mw/health/health_monitor.h`` (includes all others)
     - ``score/health_monitor/health_monitor.h`` and ``score/health_monitor/health_monitor_builder.h``
   * - ``score/mw/health/common.h``
     - ``score/health_monitor/time_range.h`` and ``score/health_monitor/error.h``
   * - ``score/mw/health/deadline_monitor.h``
     - ``score/health_monitor/deadline_monitor.h``, ``score/health_monitor/deadline_monitor_builder.h`` and ``score/health_monitor/deadline.h``
   * - ``score/mw/health/heartbeat_monitor.h``
     - ``score/health_monitor/heartbeat_monitor.h`` and ``score/health_monitor/heartbeat_monitor_builder.h``
   * - ``score/mw/health/logic_monitor.h``
     - ``score/health_monitor/logic_monitor.h`` and ``score/health_monitor/logic_monitor_builder.h``
   * - ``score/mw/health/thread.h``
     - ``score/health_monitor/thread_parameters.h``
   * - ``score/mw/health/tag.h``
     - ``score/health_monitor/tag.h``
   * - None
     - ``score/health_monitor/taken.h``
   * - None
     - ``score/health_monitor/supervisor_client.h``
   * - None
     - ``score/health_monitor/mock_health_monitor.h``, ``mock_deadline_monitor.h``, ``mock_deadline.h``, ``mock_heartbeat_monitor.h``, ``mock_logic_monitor.h``, ``mock_taken.h``

The new ``health_monitor.h`` does not include the builder headers.
Include each header that the code uses.

Namespaces
==========

.. list-table::
   :header-rows: 1

   * - Old
     - New
   * - ``score::mw::health``
     - ``score::health_monitor``
   * - ``score::mw::health::deadline``
     - ``score::health_monitor``
   * - ``score::mw::health::heartbeat``
     - ``score::health_monitor``
   * - ``score::mw::health::logic``
     - ``score::health_monitor``
   * - ``score::mw::health::internal`` (``FFICode``, ``FFIHandle``, ``RustDroppable``, ``DroppableFFIHandle``)
     - Removed
   * - None
     - ``score::health_monitor::testing`` (mocks and ``MakeTaken()``)

Return types
============

.. list-table::
   :header-rows: 1

   * - Old
     - New
   * - ``score::cpp::expected<T, Error>``
     - ``score::Result<T>``
   * - ``void`` with an assert on failure
     - ``score::Result<void>``
   * - Monitor or deadline by value
     - ``Taken<T>``, a move-only handle with shared ownership
   * - ``HealthMonitor`` by value
     - ``std::unique_ptr<HealthMonitor>``

Access a ``Taken<T>`` through ``->``, ``*`` or ``Get()``.
Access the health monitor through ``->``.

HealthMonitorBuilder
====================

.. list-table::
   :header-rows: 1

   * - Old
     - New
     - Notes
   * - ``HealthMonitorBuilder()``
     - ``HealthMonitorBuilder{}``
     - The new constructor is implicit.
   * - ``AddDeadlineMonitor(const MonitorTag&, deadline::DeadlineMonitorBuilder&&) &&``
     - ``AddDeadlineMonitor(MonitorTagView, DeadlineMonitorBuilder&&) && noexcept``
     - The builder keeps a copy of the tag. The caller can destroy the text when the call returns.
   * - ``AddHeartbeatMonitor(const MonitorTag&, heartbeat::HeartbeatMonitorBuilder&&) &&``
     - ``AddHeartbeatMonitor(MonitorTagView, HeartbeatMonitorBuilder&&) && noexcept``
     - The builder keeps a copy of the tag. The caller can destroy the text when the call returns.
   * - ``AddLogicMonitor(const MonitorTag&, logic::LogicMonitorBuilder&&) &&``
     - ``AddLogicMonitor(MonitorTagView, LogicMonitorBuilder&&) && noexcept``
     - The builder keeps a copy of the tag. The caller can destroy the text when the call returns.
   * - ``WithSupervisorApiCycle(std::chrono::milliseconds) &&``
     - ``WithSupervisorApiCycle(std::chrono::milliseconds) && noexcept``
     - The default stays 500 ms. A negative value no longer asserts. ``Build()`` rejects it.
   * - ``WithInternalProcessingCycle(std::chrono::milliseconds) &&``
     - ``WithInternalProcessingCycle(std::chrono::milliseconds) && noexcept``
     - The default stays 100 ms. A negative value no longer asserts. ``Build()`` rejects it.
   * - ``WithThreadParameters(ThreadParameters&&) &&``
     - ``WithThreadParameters(ThreadParameters&&) && noexcept``
     -
   * - ``score::cpp::expected<HealthMonitor, Error> Build() &&``
     - ``score::Result<std::unique_ptr<HealthMonitor>> Build() && noexcept``
     - See the error mapping.

HealthMonitor
=============

.. list-table::
   :header-rows: 1

   * - Old
     - New
     - Notes
   * - ``class HealthMonitor final``, movable
     - Abstract ``class HealthMonitor``, not copyable and not movable
     - ``HealthMonitorMock`` implements it for tests.
   * - ``expected<deadline::DeadlineMonitor, Error> GetDeadlineMonitor(const MonitorTag&)``
     - ``Result<Taken<DeadlineMonitor>> GetDeadlineMonitor(MonitorTagView) noexcept``
     -
   * - ``expected<heartbeat::HeartbeatMonitor, Error> GetHeartbeatMonitor(const MonitorTag&)``
     - ``Result<Taken<HeartbeatMonitor>> GetHeartbeatMonitor(MonitorTagView) noexcept``
     -
   * - ``expected<logic::LogicMonitor, Error> GetLogicMonitor(const MonitorTag&)``
     - ``Result<Taken<LogicMonitor>> GetLogicMonitor(MonitorTagView) noexcept``
     -
   * - ``void Start()``
     - ``score::Result<void> Start() noexcept``
     - The old call aborts on failure. The new call returns ``kNotTaken``, ``kSupervisorUnavailable`` or ``kAlreadyStarted``.

Deadline monitor
================

.. list-table::
   :header-rows: 1

   * - Old
     - New
     - Notes
   * - ``deadline::DeadlineMonitorBuilder()``
     - ``DeadlineMonitorBuilder{}``
     -
   * - ``DeadlineMonitorBuilder::AddDeadline(const DeadlineTag&, const TimeRange&) &&``
     - ``DeadlineMonitorBuilder::AddDeadline(DeadlineTagView, const TimeRange&) && noexcept``
     - The builder keeps a copy of the tag. A repeated deadline tag makes ``Build()`` fail. A monitor without deadlines makes ``Build()`` fail.
   * - ``class deadline::DeadlineMonitor final``, movable
     - Abstract ``class DeadlineMonitor``, not movable
     - Held as ``Taken<DeadlineMonitor>``. ``DeadlineMonitorMock`` implements it.
   * - ``expected<Deadline, Error> DeadlineMonitor::GetDeadline(const DeadlineTag&)``
     - ``Result<Taken<Deadline>> DeadlineMonitor::GetDeadline(DeadlineTagView) noexcept``
     - Threads can call it concurrently.
   * - ``class deadline::Deadline final``, movable
     - Abstract ``class Deadline``, not movable
     - Held as ``Taken<Deadline>``. ``DeadlineMock`` implements it.
   * - ``expected<DeadlineHandle, Error> Deadline::Start()``
     - ``Result<DeadlineHandle> Deadline::Start() noexcept``
     -
   * - ``deadline::DeadlineHandle``
     - ``DeadlineHandle``
     - Move-constructible in both.
   * - ``void DeadlineHandle::Stop()``
     - ``void DeadlineHandle::Stop() noexcept``
     - The old call aborts on a moved-from handle. The new call does nothing.
   * - ``~Deadline()`` asserts that no handle exists
     - Precondition: the handle is destroyed before its ``Taken<Deadline>``
     -
   * - None
     - ``MonitorTagView GetTag() const noexcept``
     - The result refers to the copy of the monitor tag in the monitor. It is valid while the monitor exists.

Heartbeat monitor
=================

.. list-table::
   :header-rows: 1

   * - Old
     - New
     - Notes
   * - ``heartbeat::HeartbeatMonitorBuilder(const TimeRange&)``
     - ``explicit HeartbeatMonitorBuilder(const TimeRange&) noexcept``
     - ``Build()`` still rejects a minimum that is at most half the internal cycle.
   * - ``class heartbeat::HeartbeatMonitor final``, movable
     - Abstract ``class HeartbeatMonitor``, not movable
     - Held as ``Taken<HeartbeatMonitor>``. ``HeartbeatMonitorMock`` implements it.
   * - ``void HeartbeatMonitor::Heartbeat()``
     - ``void HeartbeatMonitor::Heartbeat() noexcept``
     - Any thread can call it. More than one heartbeat in one internal cycle is a failure.
   * - None
     - ``MonitorTagView GetTag() const noexcept``
     - The result refers to the copy of the monitor tag in the monitor. It is valid while the monitor exists.

Logic monitor
=============

.. list-table::
   :header-rows: 1

   * - Old
     - New
     - Notes
   * - ``logic::LogicMonitorBuilder(const StateTag&)``
     - ``explicit LogicMonitorBuilder(StateTagView) noexcept``
     - The builder keeps a copy of the tag.
   * - ``AddState(const StateTag&, const std::vector<StateTag>&) &&``
     - ``AddState(StateTagView, score::cpp::span<const StateTagView>) && noexcept``
     - The builder keeps a copy of each tag. A ``std::vector`` or ``std::array`` of views converts to the span.
   * - ``class logic::LogicMonitor final``, movable
     - Abstract ``class LogicMonitor``, not movable
     - Held as ``Taken<LogicMonitor>``. ``LogicMonitorMock`` implements it.
   * - ``expected<StateTag, Error> LogicMonitor::Transition(const StateTag&)``
     - ``Result<StateTagView> LogicMonitor::Transition(StateTagView) noexcept``
     - The result refers to the copy of the state tag in the monitor. It is valid while the monitor exists.
   * - ``expected<StateTag, Error> LogicMonitor::State()``
     - ``Result<StateTagView> LogicMonitor::State() const noexcept``
     - The new call is ``const``. The result refers to the copy of the state tag in the monitor.
   * - None
     - ``MonitorTagView GetTag() const noexcept``
     - The result refers to the copy of the monitor tag in the monitor. It is valid while the monitor exists.

Tags
====

Each kind of tag has an owning type and a view type.
Each parameter of the new API that takes a tag takes the view type.
An owning tag converts implicitly to the view of its kind.

.. list-table::
   :header-rows: 1

   * - Old
     - New
     - Notes
   * - ``class MonitorTag : public Tag<MonitorTag>``
     - ``using MonitorTag = BasicMonitorTag<std::allocator<char>>``
     - Owns a copy of its text. Move-only, because a copy allocates.
   * - None
     - ``template <typename Allocator> using BasicMonitorTag = details::Tag<details::MonitorTagKind, Allocator>``
     - Owns a copy of its text in memory from ``Allocator``, which allocates ``char``.
       The allocator must propagate on move assignment or always compare equal, so a move never allocates.
   * - None
     - ``using MonitorTagView = details::TagView<details::MonitorTagKind>``
     - Refers to text that it does not own. Trivially copyable.
   * - ``class DeadlineTag : public Tag<DeadlineTag>``
     - ``DeadlineTag``, ``BasicDeadlineTag<Allocator>`` and ``DeadlineTagView``
     - The same as the monitor tag types.
   * - ``class StateTag : public Tag<StateTag>``
     - ``StateTag``, ``BasicStateTag<Allocator>`` and ``StateTagView``
     - The same as the monitor tag types.
   * - ``explicit Tag(const char (&)[N])``
     - ``explicit Tag(std::string_view, const Allocator& = Allocator{}) noexcept``
     - Copies the text. An allocation failure terminates the process.
   * - None
     - ``explicit Tag(TagView, const Allocator& = Allocator{}) noexcept``
     - Copies the text of the view. ``Tag{other.View()}`` copies a tag.
   * - None
     - ``constexpr explicit TagView(std::string_view) noexcept``
     - The text must outlive the view.
   * - None
     - ``TagView(const Tag&) noexcept``
     - Implicit. The view refers to the text of the tag.
       A temporary tag does not convert, because the view would dangle at the end of the full expression.
   * - ``operator==``, ``operator!=`` (members)
     - ``operator==``, ``operator!=`` (hidden friends)
     - Both compare the text. A tag and a view of the same kind compare with each other.
   * - None
     - ``Data()``, ``Size()``
     - The text of an owning tag ends with a null character. The text of a view does not in general.
   * - None
     - ``Tag::View()``
     - A temporary tag has no view, because the view would dangle at the end of the full expression.

TimeRange
=========

.. list-table::
   :header-rows: 1

   * - Old
     - New
     - Notes
   * - ``TimeRange`` in ``common.h``
     - ``TimeRange`` in ``time_range.h``
     -
   * - ``TimeRange(std::chrono::milliseconds, std::chrono::milliseconds)``
     - ``static score::Result<TimeRange> Create(std::chrono::milliseconds, std::chrono::milliseconds) noexcept``
     - The constructor aborts if ``min < 0`` or ``min > max``. It is still available, but deprecated. ``Create()`` returns ``ErrorCode::kInvalidArgument`` instead.
   * - ``std::uint64_t MinMs() const``
     - ``std::chrono::milliseconds Min() const noexcept``
     -
   * - ``std::uint64_t MaxMs() const``
     - ``std::chrono::milliseconds Max() const noexcept``
     -

Thread parameters
=================

.. list-table::
   :header-rows: 1

   * - Old
     - New
     - Notes
   * - ``SchedulerPolicy::Other``
     - ``SchedulerPolicy::kOther``
     -
   * - ``SchedulerPolicy::Fifo``
     - ``SchedulerPolicy::kFifo``
     -
   * - ``SchedulerPolicy::RoundRobin``
     - ``SchedulerPolicy::kRoundRobin``
     -
   * - ``int32_t SchedulerPolicyPriorityMin(SchedulerPolicy)``
     - ``std::int32_t SchedulerPolicyPriorityMin(SchedulerPolicy) noexcept``
     -
   * - ``int32_t SchedulerPolicyPriorityMax(SchedulerPolicy)``
     - ``std::int32_t SchedulerPolicyPriorityMax(SchedulerPolicy) noexcept``
     -
   * - ``SchedulerParameters(SchedulerPolicy, int32_t)``
     - ``constexpr SchedulerParameters(SchedulerPolicy, std::int32_t) noexcept``
     - The old constructor aborts on a priority outside the range. ``Build()`` now returns ``kInvalidArgument``.
   * - ``SchedulerParameters::Policy()``, ``Priority()``
     - ``SchedulerParameters::Policy()``, ``Priority()``
     - Now ``constexpr`` and ``noexcept``.
   * - ``ThreadParameters()``
     - ``ThreadParameters{}``
     -
   * - ``ThreadParameters::WithSchedulerParameters(SchedulerParameters) &&``
     - ``ThreadParameters::WithSchedulerParameters(SchedulerParameters) && noexcept``
     -
   * - ``ThreadParameters::Affinity(const std::vector<size_t>&) &&``
     - ``ThreadParameters::WithAffinity(score::cpp::span<const std::size_t>) && noexcept``
     - Renamed.
   * - ``ThreadParameters::StackSize(size_t) &&``
     - ``ThreadParameters::WithStackSize(std::size_t) && noexcept``
     - Renamed.
   * - None
     - ``GetSchedulerParameters()``, ``GetAffinity()``, ``GetStackSize()``
     -

Removed snake_case API
======================

The old API keeps deprecated snake_case forwarders.
The new API has no snake_case names.

.. list-table::
   :header-rows: 1

   * - Old (deprecated)
     - New
   * - ``HealthMonitorBuilder::add_deadline_monitor()``
     - ``HealthMonitorBuilder::AddDeadlineMonitor()``
   * - ``HealthMonitorBuilder::add_heartbeat_monitor()``
     - ``HealthMonitorBuilder::AddHeartbeatMonitor()``
   * - ``HealthMonitorBuilder::add_logic_monitor()``
     - ``HealthMonitorBuilder::AddLogicMonitor()``
   * - ``HealthMonitorBuilder::with_supervisor_api_cycle()``
     - ``HealthMonitorBuilder::WithSupervisorApiCycle()``
   * - ``HealthMonitorBuilder::with_internal_processing_cycle()``
     - ``HealthMonitorBuilder::WithInternalProcessingCycle()``
   * - ``HealthMonitorBuilder::thread_parameters()``
     - ``HealthMonitorBuilder::WithThreadParameters()``
   * - ``HealthMonitorBuilder::build()``
     - ``HealthMonitorBuilder::Build()``
   * - ``HealthMonitor::get_deadline_monitor()``
     - ``HealthMonitor::GetDeadlineMonitor()``
   * - ``HealthMonitor::get_heartbeat_monitor()``
     - ``HealthMonitor::GetHeartbeatMonitor()``
   * - ``HealthMonitor::get_logic_monitor()``
     - ``HealthMonitor::GetLogicMonitor()``
   * - ``HealthMonitor::start()``
     - ``HealthMonitor::Start()``
   * - ``DeadlineMonitorBuilder::add_deadline()``
     - ``DeadlineMonitorBuilder::AddDeadline()``
   * - ``DeadlineMonitor::get_deadline()``
     - ``DeadlineMonitor::GetDeadline()``
   * - ``Deadline::start()``
     - ``Deadline::Start()``
   * - ``DeadlineHandle::stop()``
     - ``DeadlineHandle::Stop()``
   * - ``HeartbeatMonitor::heartbeat()``
     - ``HeartbeatMonitor::Heartbeat()``
   * - ``LogicMonitorBuilder::add_state()``
     - ``LogicMonitorBuilder::AddState()``
   * - ``LogicMonitor::transition()``
     - ``LogicMonitor::Transition()``
   * - ``LogicMonitor::state()``
     - ``LogicMonitor::State()``
   * - ``TimeRange::min_ms()``
     - ``TimeRange::Min()``
   * - ``TimeRange::max_ms()``
     - ``TimeRange::Max()``
   * - ``scheduler_policy_priority_min()``
     - ``SchedulerPolicyPriorityMin()``
   * - ``scheduler_policy_priority_max()``
     - ``SchedulerPolicyPriorityMax()``
   * - ``SchedulerParameters::policy()``
     - ``SchedulerParameters::Policy()``
   * - ``SchedulerParameters::priority()``
     - ``SchedulerParameters::Priority()``
   * - ``ThreadParameters::scheduler_parameters()``
     - ``ThreadParameters::WithSchedulerParameters()``
   * - ``ThreadParameters::affinity()``
     - ``ThreadParameters::WithAffinity()``
   * - ``ThreadParameters::stack_size()``
     - ``ThreadParameters::WithStackSize()``

Error mapping
=============

The old ``enum class Error`` carries the FFI return codes.
The new ``enum class ErrorCode`` lives in a ``score::result`` error domain.
One old code can map to more than one new code, so the table lists each call.

.. list-table::
   :header-rows: 1

   * - Call
     - Condition
     - Old ``Error``
     - New ``ErrorCode``
   * - ``HealthMonitorBuilder::Build()``
     - No monitor was added
     - ``WrongState``
     - ``kNoMonitors``
   * - ``HealthMonitorBuilder::Build()``
     - Supervisor cycle is not a multiple of the internal cycle
     - ``InvalidArgument``
     - ``kInvalidArgument``
   * - ``HealthMonitorBuilder::Build()``
     - A cycle is zero, negative or above ``steady_clock::duration::max()``
     - Assert for a negative cycle
     - ``kInvalidArgument``
   * - ``HealthMonitorBuilder::Build()``
     - Heartbeat minimum is at most half the internal cycle
     - ``InvalidArgument``
     - ``kInvalidArgument``
   * - ``HealthMonitorBuilder::Build()``
     - A logic monitor has no states
     - ``WrongState``
     - ``kInvalidArgument``
   * - ``HealthMonitorBuilder::Build()``
     - A transition target or the initial state is not added
     - ``InvalidArgument``
     - ``kInvalidArgument``
   * - ``HealthMonitorBuilder::Build()``
     - A monitor tag repeats
     - Accepted, the last one wins
     - ``kInvalidArgument``
   * - ``HealthMonitorBuilder::Build()``
     - A deadline tag or a state repeats
     - Accepted, the last one wins
     - ``kInvalidArgument``
   * - ``HealthMonitorBuilder::Build()``
     - A deadline monitor has no deadline
     - Accepted
     - ``kInvalidArgument``
   * - ``HealthMonitorBuilder::Build()``
     - A priority is outside the range of its policy
     - Assert in ``SchedulerParameters``
     - ``kInvalidArgument``
   * - ``HealthMonitor::Get*Monitor()``
     - No monitor of this kind has the tag
     - ``NotFound``
     - ``kUnknownTag``
   * - ``HealthMonitor::Get*Monitor()``
     - An earlier call returned the monitor
     - ``NotFound``
     - ``kAlreadyTaken``
   * - ``HealthMonitor::Get*Monitor()``
     - ``Start()`` succeeded earlier
     - ``NotFound``
     - ``kAlreadyStarted``
   * - ``HealthMonitor::Start()``
     - A monitor is not taken
     - Assert
     - ``kNotTaken``
   * - ``HealthMonitor::Start()``
     - The supervisor is not reachable
     - Not reported
     - ``kSupervisorUnavailable``
   * - ``HealthMonitor::Start()``
     - An earlier call started the worker
     - Assert
     - ``kAlreadyStarted``
   * - ``DeadlineMonitor::GetDeadline()``
     - No deadline has the tag
     - ``NotFound``
     - ``kUnknownTag``
   * - ``DeadlineMonitor::GetDeadline()``
     - A handle of the deadline exists
     - ``AlreadyExists``
     - ``kAlreadyTaken``
   * - ``Deadline::Start()``
     - A handle of the deadline exists
     - ``WrongState``
     - ``kDeadlineRunning``
   * - ``Deadline::Start()``
     - The deadline missed its range earlier
     - ``Failed``
     - ``kDeadlineFailed``
   * - ``LogicMonitor::Transition()``
     - The current state does not allow the target
     - ``Failed``
     - ``kInvalidTransition``
   * - ``LogicMonitor::Transition()``
     - An earlier transition failed
     - ``Failed``
     - ``kInvalidState``
   * - ``LogicMonitor::State()``
     - An earlier transition failed
     - ``Failed``
     - ``kInvalidState``
   * - None
     - Null pointer over FFI
     - ``NullParameter``
     - No counterpart

To check an error, compare ``result.error()`` with an ``ErrorCode`` value, for example ``result.error() == ErrorCode::kAlreadyTaken``.
``MakeError()`` and ``ErrorDomain`` in ``error.h`` create errors and their messages.

Behaviour changes
=================

A ``Taken<T>`` handle shares ownership of its object with the health monitor.
A taken monitor or deadline stays valid after the health monitor is destroyed, but nothing checks it then.
Destroying a ``Taken<Deadline>`` makes the deadline available to the next ``GetDeadline()`` call.
``HealthMonitor::Get*Monitor()`` fails after a successful ``Start()``.
``HealthMonitor::Start()`` connects to the supervisor, so call it before ``report_running()``.
The process terminates if the worker thread cannot start or cannot apply its ``ThreadParameters``.
An allocation failure before ``Start()`` returns terminates the process.
The builders, ``Build()`` and ``Start()`` are ``noexcept``.
The health monitor does not allocate memory after ``Start()``.
The process terminates if a deadline would end later than 2^32 - 1 ms after the creation of its monitor.
The worker stops the alive notifications at the first failure, so the supervisor detects it.

Test support
============

The old API has no mocks.
The new ``:mock`` target gives gmock classes in ``score::health_monitor::testing``.

.. list-table::
   :header-rows: 1

   * - Interface
     - Mock
     - Header
   * - ``HealthMonitor``
     - ``HealthMonitorMock``
     - ``score/health_monitor/mock_health_monitor.h``
   * - ``DeadlineMonitor``
     - ``DeadlineMonitorMock``
     - ``score/health_monitor/mock_deadline_monitor.h``
   * - ``Deadline``
     - ``DeadlineMock``
     - ``score/health_monitor/mock_deadline.h``
   * - ``HeartbeatMonitor``
     - ``HeartbeatMonitorMock``
     - ``score/health_monitor/mock_heartbeat_monitor.h``
   * - ``LogicMonitor``
     - ``LogicMonitorMock``
     - ``score/health_monitor/mock_logic_monitor.h``
   * - ``Taken<T>``
     - ``MakeTaken(T&)``
     - ``score/health_monitor/mock_taken.h``

``MakeTaken()`` wraps a mock in a ``Taken<T>`` that owns nothing, so a mocked ``Get*`` call can return it.

Example
=======

Old code, from ``examples/cpp_health_monitor_supervised_app/main.cpp`` in release v0.11.0:

.. code-block:: cpp

   #include <score/mw/health/common.h>
   #include <score/mw/health/health_monitor.h>
   #include <score/mw/log/rust/stdout_logger_init.h>

   score::mw::log::rust::StdoutLoggerBuilder builder;
   builder.Context("APP").LogLevel(score::mw::log::rust::LogLevel::Verbose).SetAsDefaultLogger();

   using namespace score::mw::health;

   auto builder_mon = deadline::DeadlineMonitorBuilder().AddDeadline(
       DeadlineTag("deadline_1"), TimeRange(std::chrono::milliseconds(50), std::chrono::milliseconds(100)));
   MonitorTag ident("monitor");

   auto hm_res = HealthMonitorBuilder()
                     .AddDeadlineMonitor(ident, std::move(builder_mon))
                     .WithInternalProcessingCycle(std::chrono::milliseconds(50))
                     .WithSupervisorApiCycle(std::chrono::milliseconds(50))
                     .Build();
   auto hm = std::move(*hm_res);

   auto deadline_monitor_res = hm.GetDeadlineMonitor(ident);
   hm.Start();
   score::mw::lifecycle::report_running();

   auto deadline_mon = std::move(*deadline_monitor_res);
   auto deadline_res = deadline_mon.GetDeadline(DeadlineTag("deadline_1"));
   auto deadline_guard = deadline_res.value().Start();

New code:

.. code-block:: cpp

   #include <score/health_monitor/deadline.h>
   #include <score/health_monitor/deadline_monitor.h>
   #include <score/health_monitor/deadline_monitor_builder.h>
   #include <score/health_monitor/health_monitor.h>
   #include <score/health_monitor/health_monitor_builder.h>
   #include <score/health_monitor/tag.h>
   #include <score/health_monitor/time_range.h>

   using namespace score::health_monitor;

   auto deadline_builder = DeadlineMonitorBuilder{}.AddDeadline(
       DeadlineTagView{"deadline_1"},
       TimeRange::Create(std::chrono::milliseconds(50), std::chrono::milliseconds(100)).value());
   const MonitorTag kDeadlineMonitor{"deadline_monitor"};

   auto hm_res = HealthMonitorBuilder{}
                     .AddDeadlineMonitor(kDeadlineMonitor, std::move(deadline_builder))
                     .WithInternalProcessingCycle(std::chrono::milliseconds(50))
                     .WithSupervisorApiCycle(std::chrono::milliseconds(50))
                     .Build();
   const auto hm = std::move(hm_res).value();

   const auto deadline_mon = hm->GetDeadlineMonitor(kDeadlineMonitor).value();
   const auto deadline = deadline_mon->GetDeadline(DeadlineTagView{"deadline_1"}).value();

   if (!hm->Start().has_value())
   {
       return EXIT_FAILURE;
   }
   score::mw::lifecycle::report_running();

   const auto deadline_guard = deadline->Start();

The short form calls ``value()`` without a check, which aborts on an error.
Production code checks ``has_value()`` first, as the example application does.

The current example also uses a heartbeat monitor and a logic monitor.
See ``examples/cpp_health_monitor_supervised_app/main.cpp`` and ``tests/integration/complex_monitoring/component_complex_monitoring.cpp``.
