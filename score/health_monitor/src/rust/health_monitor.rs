// *******************************************************************************
// Copyright (c) 2026 Contributors to the Eclipse Foundation
//
// See the NOTICE file(s) distributed with this work for additional
// information regarding copyright ownership.
//
// This program and the accompanying materials are made available under the
// terms of the Apache License Version 2.0 which is available at
// <https://www.apache.org/licenses/LICENSE-2.0>
//
// SPDX-License-Identifier: Apache-2.0
// *******************************************************************************

use crate::common::{is_whole_millis, Monitor, MonitorEvalHandle};
use crate::deadline::{DeadlineMonitor, DeadlineMonitorBuilder};
use crate::heartbeat::{HeartbeatMonitor, HeartbeatMonitorBuilder};
use crate::log::{error, info, ScoreDebug};
use crate::logic::{LogicMonitor, LogicMonitorBuilder};
use crate::protected_memory::ProtectedMemoryAllocator;
#[cfg(not(feature = "stub_supervisor_api_client"))]
use crate::supervisor_api_client::score_supervisor_api_client::AliveSupervisorClient;
#[cfg(feature = "stub_supervisor_api_client")]
use crate::supervisor_api_client::stub_supervisor_api_client::StubSupervisorClient;
use crate::supervisor_api_client::SupervisorClient;
use crate::tag::MonitorTag;
use crate::worker::{MonitoringLogic, UniqueThreadRunner};
use containers::fixed_capacity::FixedCapacityVec;
use core::time::Duration;
use thread::ThreadParameters;

/// Errors of the health monitor API.
///
/// The values are the values of `score::health_monitor::ErrorCode` of the C++ implementation.
/// No error has value 7 (`kDeadlineRunning`).
#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash, ScoreDebug)]
pub enum HealthMonitorError {
    /// No monitor or deadline has this tag.
    UnknownTag = 1,
    /// The monitor or deadline with this tag was already returned once.
    AlreadyTaken = 2,
    /// `start` found a monitor that the application did not take.
    NotTaken = 3,
    /// The health monitor runs, so monitors can no longer be taken or started.
    AlreadyStarted = 4,
    /// The builder has no monitor.
    NoMonitors = 5,
    /// An argument or a configuration value is not valid.
    InvalidArgument = 6,
    /// The deadline missed its range earlier, so it cannot start again.
    DeadlineFailed = 8,
    /// The current state does not allow this transition.
    InvalidTransition = 9,
    /// An earlier invalid transition put the logic monitor in a failed state.
    InvalidState = 10,
    /// The health monitor cannot connect to its supervisor.
    SupervisorUnavailable = 11,
}

impl HealthMonitorError {
    /// The message of this error, the same text as the C++ implementation.
    pub const fn message(self) -> &'static str {
        match self {
            Self::UnknownTag => "Unknown tag",
            Self::AlreadyTaken => "Already taken",
            Self::NotTaken => "Monitor not taken",
            Self::AlreadyStarted => "Health monitor already started",
            Self::NoMonitors => "No monitors",
            Self::InvalidArgument => "Invalid argument",
            Self::DeadlineFailed => "Deadline failed",
            Self::InvalidTransition => "Invalid transition",
            Self::InvalidState => "Invalid state",
            Self::SupervisorUnavailable => "Supervisor unavailable",
        }
    }
}

impl core::fmt::Display for HealthMonitorError {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        f.write_str(self.message())
    }
}

impl core::error::Error for HealthMonitorError {}

/// Checks that both cycles are positive whole milliseconds.
/// The supervisor cycle must be a multiple of the internal cycle.
fn check_cycles(supervisor_api_cycle: Duration, internal_processing_cycle: Duration) -> Result<(), HealthMonitorError> {
    if supervisor_api_cycle.is_zero() || internal_processing_cycle.is_zero() {
        error!(
            "Supervisor API cycle duration {:?} and internal processing cycle interval {:?} must be positive.",
            supervisor_api_cycle, internal_processing_cycle
        );
        return Err(HealthMonitorError::InvalidArgument);
    }
    // The millisecond arithmetic would truncate a fraction of a millisecond.
    if !is_whole_millis(supervisor_api_cycle) || !is_whole_millis(internal_processing_cycle) {
        error!(
            "Supervisor API cycle duration {:?} and internal processing cycle interval {:?} must be whole milliseconds.",
            supervisor_api_cycle,
            internal_processing_cycle
        );
        return Err(HealthMonitorError::InvalidArgument);
    }
    if !supervisor_api_cycle
        .as_millis()
        .is_multiple_of(internal_processing_cycle.as_millis())
    {
        error!(
            "Supervisor API cycle duration {:?} must be a multiple of internal processing cycle interval {:?}",
            supervisor_api_cycle, internal_processing_cycle
        );
        return Err(HealthMonitorError::InvalidArgument);
    }
    Ok(())
}

/// Builder for the [`HealthMonitor`].
pub struct HealthMonitorBuilder {
    deadline_monitor_builders: Vec<(MonitorTag, DeadlineMonitorBuilder)>,
    heartbeat_monitor_builders: Vec<(MonitorTag, HeartbeatMonitorBuilder)>,
    logic_monitor_builders: Vec<(MonitorTag, LogicMonitorBuilder)>,
    supervisor_api_cycle: Duration,
    internal_processing_cycle: Duration,
    thread_parameters: ThreadParameters,
}

impl HealthMonitorBuilder {
    /// Create a new [`HealthMonitorBuilder`] instance.
    pub fn new() -> Self {
        Self {
            deadline_monitor_builders: Vec::new(),
            heartbeat_monitor_builders: Vec::new(),
            logic_monitor_builders: Vec::new(),
            supervisor_api_cycle: Duration::from_millis(500),
            internal_processing_cycle: Duration::from_millis(100),
            thread_parameters: ThreadParameters::default(),
        }
    }

    /// Add a [`DeadlineMonitor`] for the given [`MonitorTag`].
    ///
    /// - `monitor_tag` - unique tag for the [`DeadlineMonitor`].
    /// - `monitor_builder` - monitor builder to finalize.
    ///
    /// A tag used by more than one monitor, of any kind, makes [`HealthMonitorBuilder::build`] fail.
    pub fn add_deadline_monitor(mut self, monitor_tag: MonitorTag, monitor_builder: DeadlineMonitorBuilder) -> Self {
        self.add_deadline_monitor_internal(monitor_tag, monitor_builder);
        self
    }

    /// Add a [`HeartbeatMonitor`] for the given [`MonitorTag`].
    ///
    /// - `monitor_tag` - unique tag for the [`HeartbeatMonitor`].
    /// - `monitor_builder` - monitor builder to finalize.
    ///
    /// A tag used by more than one monitor, of any kind, makes [`HealthMonitorBuilder::build`] fail.
    pub fn add_heartbeat_monitor(mut self, monitor_tag: MonitorTag, monitor_builder: HeartbeatMonitorBuilder) -> Self {
        self.add_heartbeat_monitor_internal(monitor_tag, monitor_builder);
        self
    }

    /// Add a [`LogicMonitor`] for the given [`MonitorTag`].
    ///
    /// - `monitor_tag` - unique tag for the [`LogicMonitor`].
    /// - `monitor_builder` - monitor builder to finalize.
    ///
    /// A tag used by more than one monitor, of any kind, makes [`HealthMonitorBuilder::build`] fail.
    pub fn add_logic_monitor(mut self, monitor_tag: MonitorTag, monitor_builder: LogicMonitorBuilder) -> Self {
        self.add_logic_monitor_internal(monitor_tag, monitor_builder);
        self
    }

    /// Set the interval between supervisor API notifications.
    /// This duration determines how often the health monitor notifies the supervisor about system liveness.
    ///
    /// - `cycle_duration` - interval between notifications.
    pub fn with_supervisor_api_cycle(mut self, cycle_duration: Duration) -> Self {
        self.with_supervisor_api_cycle_internal(cycle_duration);
        self
    }

    /// Set the internal interval between health monitor evaluations.
    ///
    /// - `cycle_duration` - interval between evaluations.
    pub fn with_internal_processing_cycle(mut self, cycle_duration: Duration) -> Self {
        self.with_internal_processing_cycle_internal(cycle_duration);
        self
    }

    /// Set the monitoring thread parameters.
    ///
    /// - `thread_parameters` - monitoring thread parameters.
    pub fn thread_parameters(mut self, thread_parameters: ThreadParameters) -> Self {
        self.thread_parameters_internal(thread_parameters);
        self
    }

    /// Build a new [`HealthMonitor`] instance based on provided parameters.
    ///
    /// Returns the error of the first failed check, in this order:
    /// - [`HealthMonitorError::InvalidArgument`] if a cycle is zero or not whole milliseconds.
    /// - [`HealthMonitorError::InvalidArgument`] if the supervisor cycle is not a multiple of the internal cycle.
    /// - [`HealthMonitorError::NoMonitors`] if no monitor was added.
    /// - [`HealthMonitorError::InvalidArgument`] if a monitor tag repeats or a monitor configuration is invalid.
    ///
    /// Thread parameters are not checked.
    pub fn build(self) -> Result<HealthMonitor, HealthMonitorError> {
        check_cycles(self.supervisor_api_cycle, self.internal_processing_cycle)?;

        // Check number of monitors.
        let num_monitors = self.deadline_monitor_builders.len()
            + self.heartbeat_monitor_builders.len()
            + self.logic_monitor_builders.len();
        if num_monitors == 0 {
            error!("No monitors have been added. HealthMonitor cannot be created.");
            return Err(HealthMonitorError::NoMonitors);
        }

        self.check_unique_tags()?;

        // Create allocator.
        let allocator = ProtectedMemoryAllocator {};

        // Create deadline monitors.
        let mut deadline_monitors = Vec::with_capacity(self.deadline_monitor_builders.len());
        for (tag, builder) in self.deadline_monitor_builders {
            let monitor = builder.build(tag, &allocator)?;
            deadline_monitors.push((tag, Some(MonitorState::Available(monitor))));
        }

        // Create heartbeat monitors.
        let mut heartbeat_monitors = Vec::with_capacity(self.heartbeat_monitor_builders.len());
        for (tag, builder) in self.heartbeat_monitor_builders {
            let monitor = builder.build(tag, self.internal_processing_cycle, &allocator)?;
            heartbeat_monitors.push((tag, Some(MonitorState::Available(monitor))));
        }

        // Create logic monitors.
        let mut logic_monitors = Vec::with_capacity(self.logic_monitor_builders.len());
        for (tag, builder) in self.logic_monitor_builders {
            let monitor = builder.build(tag, &allocator)?;
            logic_monitors.push((tag, Some(MonitorState::Available(monitor))));
        }

        Ok(HealthMonitor {
            deadline_monitors,
            heartbeat_monitors,
            logic_monitors,
            worker: UniqueThreadRunner::new(self.internal_processing_cycle, self.thread_parameters),
            supervisor_api_cycle: self.supervisor_api_cycle,
            started: false,
        })
    }

    /// Fails with [`HealthMonitorError::InvalidArgument`] if two monitors of any kinds share a tag.
    fn check_unique_tags(&self) -> Result<(), HealthMonitorError> {
        let tags = self
            .deadline_monitor_builders
            .iter()
            .map(|(tag, _)| tag)
            .chain(self.heartbeat_monitor_builders.iter().map(|(tag, _)| tag))
            .chain(self.logic_monitor_builders.iter().map(|(tag, _)| tag));
        let num_monitors = self.deadline_monitor_builders.len()
            + self.heartbeat_monitor_builders.len()
            + self.logic_monitor_builders.len();
        let mut seen: Vec<&MonitorTag> = Vec::with_capacity(num_monitors);
        for tag in tags {
            if seen.contains(&tag) {
                error!("Monitor tag {:?} is used by more than one monitor.", tag);
                return Err(HealthMonitorError::InvalidArgument);
            }
            seen.push(tag);
        }
        Ok(())
    }

    // Used by FFI and config parsing code which prefer not to move builder instance

    pub(crate) fn add_deadline_monitor_internal(
        &mut self,
        monitor_tag: MonitorTag,
        monitor_builder: DeadlineMonitorBuilder,
    ) {
        self.deadline_monitor_builders.push((monitor_tag, monitor_builder));
    }

    pub(crate) fn add_heartbeat_monitor_internal(
        &mut self,
        monitor_tag: MonitorTag,
        monitor_builder: HeartbeatMonitorBuilder,
    ) {
        self.heartbeat_monitor_builders.push((monitor_tag, monitor_builder));
    }

    pub(crate) fn add_logic_monitor_internal(&mut self, monitor_tag: MonitorTag, monitor_builder: LogicMonitorBuilder) {
        self.logic_monitor_builders.push((monitor_tag, monitor_builder));
    }

    pub(crate) fn with_supervisor_api_cycle_internal(&mut self, cycle_duration: Duration) {
        self.supervisor_api_cycle = cycle_duration;
    }

    pub(crate) fn with_internal_processing_cycle_internal(&mut self, cycle_duration: Duration) {
        self.internal_processing_cycle = cycle_duration;
    }

    pub(crate) fn thread_parameters_internal(&mut self, thread_parameters: ThreadParameters) {
        self.thread_parameters = thread_parameters;
    }
}

impl Default for HealthMonitorBuilder {
    fn default() -> Self {
        Self::new()
    }
}

/// Monitor ownership state in the [`HealthMonitor`].
enum MonitorState<M> {
    /// Monitor is available.
    Available(M),
    /// Monitor is already taken.
    Taken(MonitorEvalHandle),
}

/// Monitor container.
/// - Must be an option to ensure monitor can be taken out (not referenced).
/// - Must be an enum to ensure evaluation handle is still available for HMON after monitor is taken.
type MonitorContainer<M> = Option<MonitorState<M>>;

/// Health monitor.
pub struct HealthMonitor {
    deadline_monitors: Vec<(MonitorTag, MonitorContainer<DeadlineMonitor>)>,
    heartbeat_monitors: Vec<(MonitorTag, MonitorContainer<HeartbeatMonitor>)>,
    logic_monitors: Vec<(MonitorTag, MonitorContainer<LogicMonitor>)>,
    worker: UniqueThreadRunner,
    supervisor_api_cycle: Duration,
    /// Set once the worker runs. Stays set if the worker stops on a failure, as in C++.
    started: bool,
}

impl HealthMonitor {
    fn get_monitor<M: Monitor>(
        monitors: &mut [(MonitorTag, MonitorContainer<M>)],
        monitor_tag: MonitorTag,
    ) -> Result<M, HealthMonitorError> {
        // Tags are unique after `HealthMonitorBuilder::build`, so the first match is the only one.
        let (_, monitor_state) = monitors
            .iter_mut()
            .find(|(tag, _)| *tag == monitor_tag)
            .ok_or(HealthMonitorError::UnknownTag)?;

        match monitor_state.take() {
            Some(MonitorState::Available(monitor)) => {
                monitor_state.replace(MonitorState::Taken(monitor.get_eval_handle()));
                Ok(monitor)
            },
            Some(MonitorState::Taken(handle)) => {
                // Taken handle is inserted back.
                monitor_state.replace(MonitorState::Taken(handle));
                Err(HealthMonitorError::AlreadyTaken)
            },
            // Only a broken state leaves the container empty.
            None => Err(HealthMonitorError::AlreadyStarted),
        }
    }

    /// Get and pass ownership of a [`DeadlineMonitor`] for the given [`MonitorTag`].
    ///
    /// - `monitor_tag` - unique tag for the [`DeadlineMonitor`].
    ///
    /// Returns the [`DeadlineMonitor`], or:
    /// - [`HealthMonitorError::AlreadyStarted`] after [`HealthMonitor::start`], whatever the tag,
    /// - [`HealthMonitorError::UnknownTag`] if no deadline monitor has this tag,
    /// - [`HealthMonitorError::AlreadyTaken`] if the monitor was already returned.
    pub fn get_deadline_monitor(&mut self, monitor_tag: MonitorTag) -> Result<DeadlineMonitor, HealthMonitorError> {
        if self.started {
            return Err(HealthMonitorError::AlreadyStarted);
        }
        Self::get_monitor(&mut self.deadline_monitors, monitor_tag)
    }

    /// Get and pass ownership of a [`HeartbeatMonitor`] for the given [`MonitorTag`].
    ///
    /// - `monitor_tag` - unique tag for the [`HeartbeatMonitor`].
    ///
    /// Returns the [`HeartbeatMonitor`], or:
    /// - [`HealthMonitorError::AlreadyStarted`] after [`HealthMonitor::start`], whatever the tag,
    /// - [`HealthMonitorError::UnknownTag`] if no heartbeat monitor has this tag,
    /// - [`HealthMonitorError::AlreadyTaken`] if the monitor was already returned.
    pub fn get_heartbeat_monitor(&mut self, monitor_tag: MonitorTag) -> Result<HeartbeatMonitor, HealthMonitorError> {
        if self.started {
            return Err(HealthMonitorError::AlreadyStarted);
        }
        Self::get_monitor(&mut self.heartbeat_monitors, monitor_tag)
    }

    /// Get and pass ownership of a [`LogicMonitor`] for the given [`MonitorTag`].
    ///
    /// - `monitor_tag` - unique tag for the [`LogicMonitor`].
    ///
    /// Returns the [`LogicMonitor`], or:
    /// - [`HealthMonitorError::AlreadyStarted`] after [`HealthMonitor::start`], whatever the tag,
    /// - [`HealthMonitorError::UnknownTag`] if no logic monitor has this tag,
    /// - [`HealthMonitorError::AlreadyTaken`] if the monitor was already returned.
    pub fn get_logic_monitor(&mut self, monitor_tag: MonitorTag) -> Result<LogicMonitor, HealthMonitorError> {
        if self.started {
            return Err(HealthMonitorError::AlreadyStarted);
        }
        Self::get_monitor(&mut self.logic_monitors, monitor_tag)
    }

    /// Returns the tag of the first monitor in `entries` that is not taken.
    fn find_untaken<M>(entries: &[(MonitorTag, MonitorContainer<M>)]) -> Option<MonitorTag> {
        entries.iter().find_map(|(tag, state)| match state {
            Some(MonitorState::Taken(_)) => None,
            _ => Some(*tag),
        })
    }

    /// Pushes the evaluation handles of `entries` to `handles`.
    fn collect_handles<M>(
        entries: &[(MonitorTag, MonitorContainer<M>)],
        handles: &mut FixedCapacityVec<MonitorEvalHandle>,
    ) {
        for (_, state) in entries {
            if let Some(MonitorState::Taken(handle)) = state {
                // The capacity is the number of all monitors, so the push cannot fail.
                let _ = handles.push(handle.clone());
            }
        }
    }

    /// Start the health monitoring logic in a separate thread.
    ///
    /// From this point, the health monitor periodically checks the monitors and notifies the supervisor.
    ///
    /// # Notes
    ///
    /// Call this method before `Lifecycle.running()`, or the supervisor might consider the process not alive.
    ///
    /// Health monitoring logic stops when the [`HealthMonitor`] is dropped.
    ///
    /// # Errors
    ///
    /// - [`HealthMonitorError::AlreadyStarted`] if an earlier call started the worker, even if it stopped since.
    /// - [`HealthMonitorError::NotTaken`] if a monitor was not taken.
    /// - [`HealthMonitorError::SupervisorUnavailable`] if the supervisor cannot be reached.
    ///
    /// A failed call changes nothing, so the caller can call it again.
    ///
    /// # Panics
    ///
    /// Panics if baselibs `thread::spawn` cannot create the monitoring thread.
    pub fn start(&mut self) -> Result<(), HealthMonitorError> {
        #[cfg(not(feature = "stub_supervisor_api_client"))]
        let client = AliveSupervisorClient::new();
        #[cfg(feature = "stub_supervisor_api_client")]
        let client = StubSupervisorClient::new();
        self.start_with(client)
    }

    /// Starts like [`HealthMonitor::start`], with `client` as the supervisor client.
    fn start_with<C>(&mut self, mut client: C) -> Result<(), HealthMonitorError>
    where
        C: SupervisorClient + Send + 'static,
    {
        if self.started {
            return Err(HealthMonitorError::AlreadyStarted);
        }

        let untaken = Self::find_untaken(&self.deadline_monitors)
            .or_else(|| Self::find_untaken(&self.heartbeat_monitors))
            .or_else(|| Self::find_untaken(&self.logic_monitors));
        if let Some(tag) = untaken {
            error!(
                "All monitors must be taken before starting HealthMonitor but {:?} is not taken.",
                tag
            );
            return Err(HealthMonitorError::NotTaken);
        }

        client.connect()?;

        // Collect all monitors.
        let num_monitors = self.deadline_monitors.len() + self.heartbeat_monitors.len() + self.logic_monitors.len();
        let mut collected_monitors = FixedCapacityVec::new(num_monitors);
        Self::collect_handles(&self.deadline_monitors, &mut collected_monitors);
        Self::collect_handles(&self.heartbeat_monitors, &mut collected_monitors);
        Self::collect_handles(&self.logic_monitors, &mut collected_monitors);

        let monitoring_logic = MonitoringLogic::new(collected_monitors, self.supervisor_api_cycle, client);

        // Log before the worker starts, so a blocked log backend delays only this call and not the monitoring.
        info!("Starting monitoring thread.");
        self.worker.start(monitoring_logic);
        self.started = true;
        Ok(())
    }

    //TODO: Add possibility to run HM in the current thread - ie in main
}

#[score_testing_macros::test_mod_with_log]
#[cfg(all(test, not(loom)))]
mod tests {
    use crate::common::TimeRange;
    use crate::deadline::DeadlineMonitorBuilder;
    use crate::health_monitor::{HealthMonitorBuilder, HealthMonitorError};
    use crate::heartbeat::HeartbeatMonitorBuilder;
    use crate::logic::LogicMonitorBuilder;
    use crate::supervisor_api_client::SupervisorClient;
    use crate::tag::{DeadlineTag, MonitorTag, StateTag};
    use core::sync::atomic::{AtomicUsize, Ordering};
    use core::time::Duration;
    use std::sync::Arc;

    /// A supervisor client that counts its connections and alive notifications.
    struct TestClient {
        available: bool,
        connects: Arc<AtomicUsize>,
        notifications: Arc<AtomicUsize>,
    }

    impl TestClient {
        /// Returns a client that connects and counts in `connects` and `notifications`.
        fn available(connects: &Arc<AtomicUsize>, notifications: &Arc<AtomicUsize>) -> Self {
            Self {
                available: true,
                connects: Arc::clone(connects),
                notifications: Arc::clone(notifications),
            }
        }

        /// Returns a client that counts its connections in `connects` and fails each one.
        fn unavailable(connects: &Arc<AtomicUsize>) -> Self {
            Self {
                available: false,
                connects: Arc::clone(connects),
                notifications: Arc::new(AtomicUsize::new(0)),
            }
        }
    }

    impl SupervisorClient for TestClient {
        fn connect(&mut self) -> Result<(), HealthMonitorError> {
            self.connects.fetch_add(1, Ordering::AcqRel);
            if self.available {
                Ok(())
            } else {
                Err(HealthMonitorError::SupervisorUnavailable)
            }
        }

        fn notify_alive(&self) {
            self.notifications.fetch_add(1, Ordering::AcqRel);
        }
    }

    /// Builds a health monitor with one deadline, one heartbeat and one logic monitor, none taken.
    fn three_monitors() -> super::HealthMonitor {
        HealthMonitorBuilder::new()
            .add_deadline_monitor(MonitorTag::from("deadline_monitor"), def_deadline_monitor_builder())
            .add_heartbeat_monitor(MonitorTag::from("heartbeat_monitor"), def_heartbeat_monitor_builder())
            .add_logic_monitor(MonitorTag::from("logic_monitor"), def_logic_monitor_builder())
            .build()
            .unwrap()
    }

    fn def_heartbeat_monitor_builder() -> HeartbeatMonitorBuilder {
        let range = TimeRange::new(Duration::from_millis(100), Duration::from_millis(200));
        HeartbeatMonitorBuilder::new(range)
    }

    fn def_deadline_monitor_builder() -> DeadlineMonitorBuilder {
        let range = TimeRange::new(Duration::from_millis(100), Duration::from_millis(200));
        DeadlineMonitorBuilder::new().add_deadline(DeadlineTag::from("deadline"), range)
    }

    /// A builder with one heartbeat monitor and the given cycles.
    fn with_cycles(internal_processing_cycle: Duration, supervisor_api_cycle: Duration) -> HealthMonitorBuilder {
        HealthMonitorBuilder::new()
            .add_heartbeat_monitor(MonitorTag::from("heartbeat_monitor"), def_heartbeat_monitor_builder())
            .with_internal_processing_cycle(internal_processing_cycle)
            .with_supervisor_api_cycle(supervisor_api_cycle)
    }

    /// A builder with one logic monitor and both cycles set to `cycle`.
    fn with_long_cycles(cycle: Duration) -> HealthMonitorBuilder {
        HealthMonitorBuilder::new()
            .add_logic_monitor(MonitorTag::from("logic_monitor"), def_logic_monitor_builder())
            .with_internal_processing_cycle(cycle)
            .with_supervisor_api_cycle(cycle)
    }

    fn ms(value: u64) -> Duration {
        Duration::from_millis(value)
    }

    fn expect_invalid_argument(builder: HealthMonitorBuilder) {
        assert_eq!(builder.build().err(), Some(HealthMonitorError::InvalidArgument));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that an internal cycle of zero fails with InvalidArgument.")]
    #[test]
    fn build_zero_internal_cycle() {
        expect_invalid_argument(with_cycles(ms(0), ms(100)));
        expect_invalid_argument(with_cycles(ms(0), ms(0)));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a supervisor cycle of zero fails with InvalidArgument.")]
    #[test]
    fn build_zero_supervisor_cycle() {
        expect_invalid_argument(with_cycles(ms(100), ms(0)));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_sub_ms")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that cycles that are not a whole number of milliseconds fail with InvalidArgument instead of being truncated.")]
    #[test]
    fn build_sub_millisecond_cycles() {
        let just_below_100_ms = Duration::from_micros(99_999);
        expect_invalid_argument(with_cycles(just_below_100_ms, just_below_100_ms));
        expect_invalid_argument(with_cycles(ms(100), Duration::from_micros(100_500)));
        expect_invalid_argument(with_cycles(Duration::from_micros(500), Duration::from_micros(500)));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that cycles of u64::MAX seconds are accepted, also as a multiple of 1 ms.")]
    #[test]
    fn build_longest_cycles() {
        let longest = Duration::from_secs(u64::MAX);
        assert!(with_long_cycles(longest).build().is_ok());
        assert!(with_cycles(ms(1), longest).build().is_ok());
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a supervisor cycle equal to the internal cycle is accepted.")]
    #[test]
    fn build_equal_cycles() {
        assert!(with_cycles(ms(100), ms(100)).build().is_ok());
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a supervisor cycle below the internal cycle fails with InvalidArgument.")]
    #[test]
    fn build_supervisor_cycle_shorter_than_internal() {
        expect_invalid_argument(with_cycles(ms(100), ms(50)));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "error-guessing")]
    // #[record_property("Description", "Check that a default builder has the cycles of a new builder and builds with a monitor.")]
    #[test]
    fn build_default_builder_succeeds_with_a_monitor() {
        let builder = HealthMonitorBuilder::default();
        assert_eq!(builder.supervisor_api_cycle, ms(500));
        assert_eq!(builder.internal_processing_cycle, ms(100));

        let result = builder
            .add_heartbeat_monitor(MonitorTag::from("heartbeat_monitor"), def_heartbeat_monitor_builder())
            .build();
        assert!(result.is_ok());
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that an invalid cycle is reported before a missing monitor.")]
    #[test]
    fn build_cycle_error_comes_before_no_monitors() {
        expect_invalid_argument(HealthMonitorBuilder::new().with_internal_processing_cycle(ms(0)));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that two monitors of one kind with the same tag fail with InvalidArgument.")]
    #[test]
    fn build_repeated_tag_of_same_kind() {
        let tag = MonitorTag::from("monitor");
        expect_invalid_argument(
            HealthMonitorBuilder::new()
                .add_heartbeat_monitor(tag, def_heartbeat_monitor_builder())
                .add_heartbeat_monitor(tag, def_heartbeat_monitor_builder()),
        );
        expect_invalid_argument(
            HealthMonitorBuilder::new()
                .add_logic_monitor(tag, def_logic_monitor_builder())
                .add_logic_monitor(tag, def_logic_monitor_builder()),
        );
        expect_invalid_argument(
            HealthMonitorBuilder::new()
                .add_deadline_monitor(tag, def_deadline_monitor_builder())
                .add_deadline_monitor(tag, def_deadline_monitor_builder()),
        );
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that two monitors of different kinds with the same tag fail with InvalidArgument.")]
    #[test]
    fn build_repeated_tag_of_other_kind() {
        let tag = MonitorTag::from("monitor");
        expect_invalid_argument(
            HealthMonitorBuilder::new()
                .add_deadline_monitor(tag, def_deadline_monitor_builder())
                .add_logic_monitor(tag, def_logic_monitor_builder()),
        );
        expect_invalid_argument(
            HealthMonitorBuilder::new()
                .add_heartbeat_monitor(tag, def_heartbeat_monitor_builder())
                .add_deadline_monitor(tag, def_deadline_monitor_builder()),
        );
        expect_invalid_argument(
            HealthMonitorBuilder::new()
                .add_logic_monitor(tag, def_logic_monitor_builder())
                .add_heartbeat_monitor(tag, def_heartbeat_monitor_builder()),
        );
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that a repeated heartbeat tag with another monitor between fails with InvalidArgument.")]
    #[test]
    fn build_repeated_tag_with_another_tag_between() {
        let tag = MonitorTag::from("monitor");
        expect_invalid_argument(
            HealthMonitorBuilder::new()
                .add_heartbeat_monitor(tag, def_heartbeat_monitor_builder())
                .add_heartbeat_monitor(MonitorTag::from("other_monitor"), def_heartbeat_monitor_builder())
                .add_heartbeat_monitor(tag, def_heartbeat_monitor_builder()),
        );
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that two deadline monitors, a heartbeat and a logic monitor with different tags build.")]
    #[test]
    fn build_distinct_tags_of_all_kinds_succeeds() {
        let result = HealthMonitorBuilder::new()
            .add_heartbeat_monitor(MonitorTag::from("heartbeat"), def_heartbeat_monitor_builder())
            .add_logic_monitor(MonitorTag::from("logic"), def_logic_monitor_builder())
            .add_deadline_monitor(MonitorTag::from("deadline"), def_deadline_monitor_builder())
            .add_deadline_monitor(MonitorTag::from("other_deadline"), def_deadline_monitor_builder())
            .build();
        assert!(result.is_ok());
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that the builder and the health monitor keep the monitors of each kind in the order they were added.")]
    #[test]
    fn monitors_are_kept_in_insertion_order() {
        let heartbeat_tags = ["hb_e", "hb_b", "hb_d", "hb_a", "hb_c"].map(MonitorTag::from);
        let deadline_tags = ["dl_e", "dl_b", "dl_d", "dl_a", "dl_c"].map(MonitorTag::from);
        let logic_tags = ["lg_e", "lg_b", "lg_d", "lg_a", "lg_c"].map(MonitorTag::from);
        let mut builder = HealthMonitorBuilder::new();
        for index in 0..heartbeat_tags.len() {
            builder = builder
                .add_heartbeat_monitor(heartbeat_tags[index], def_heartbeat_monitor_builder())
                .add_deadline_monitor(deadline_tags[index], def_deadline_monitor_builder())
                .add_logic_monitor(logic_tags[index], def_logic_monitor_builder());
        }

        let tags: Vec<MonitorTag> = builder.heartbeat_monitor_builders.iter().map(|(tag, _)| *tag).collect();
        assert_eq!(tags, heartbeat_tags);
        let tags: Vec<MonitorTag> = builder.deadline_monitor_builders.iter().map(|(tag, _)| *tag).collect();
        assert_eq!(tags, deadline_tags);
        let tags: Vec<MonitorTag> = builder.logic_monitor_builders.iter().map(|(tag, _)| *tag).collect();
        assert_eq!(tags, logic_tags);

        let health_monitor = builder.build().unwrap();
        let tags: Vec<MonitorTag> = health_monitor.heartbeat_monitors.iter().map(|(tag, _)| *tag).collect();
        assert_eq!(tags, heartbeat_tags);
        let tags: Vec<MonitorTag> = health_monitor.deadline_monitors.iter().map(|(tag, _)| *tag).collect();
        assert_eq!(tags, deadline_tags);
        let tags: Vec<MonitorTag> = health_monitor.logic_monitors.iter().map(|(tag, _)| *tag).collect();
        assert_eq!(tags, logic_tags);
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__dl_cfg")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that a deadline monitor without a deadline fails with InvalidArgument, alone or next to another monitor.")]
    #[test]
    fn health_monitor_builder_build_empty_deadline_monitor() {
        let tag = MonitorTag::from("deadline_monitor");
        expect_invalid_argument(HealthMonitorBuilder::new().add_deadline_monitor(tag, DeadlineMonitorBuilder::new()));
        expect_invalid_argument(
            HealthMonitorBuilder::new()
                .add_heartbeat_monitor(MonitorTag::from("heartbeat_monitor"), def_heartbeat_monitor_builder())
                .add_deadline_monitor(tag, DeadlineMonitorBuilder::new()),
        );
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__deadline_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that the built deadline monitor returns each added deadline and no other deadline.")]
    #[test]
    fn deadline_monitor_hands_out_each_added_deadline() {
        let monitor_tag = MonitorTag::from("deadline_monitor");
        let deadline_a = DeadlineTag::from("deadline_a");
        let deadline_b = DeadlineTag::from("deadline_b");
        let range = TimeRange::new(ms(100), ms(200));
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(
                monitor_tag,
                DeadlineMonitorBuilder::new()
                    .add_deadline(deadline_a, range)
                    .add_deadline(deadline_b, range),
            )
            .build()
            .unwrap();
        let deadline_monitor = health_monitor.get_deadline_monitor(monitor_tag).unwrap();

        assert!(deadline_monitor.get_deadline(deadline_a).is_ok());
        assert!(deadline_monitor.get_deadline(deadline_b).is_ok());
        assert_eq!(
            deadline_monitor.get_deadline(DeadlineTag::from("unknown")).err(),
            Some(HealthMonitorError::UnknownTag)
        );
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_cfg")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that a heartbeat range whose minimum is too short for the internal cycle fails with InvalidArgument.")]
    #[test]
    fn health_monitor_builder_heartbeat_range_error_propagates() {
        // 2 * 10 ms does not exceed the default internal cycle of 100 ms.
        let range = TimeRange::new(ms(10), ms(20));
        expect_invalid_argument(HealthMonitorBuilder::new().add_heartbeat_monitor(
            MonitorTag::from("heartbeat_monitor"),
            HeartbeatMonitorBuilder::new(range),
        ));
    }

    fn def_logic_monitor_builder() -> LogicMonitorBuilder {
        let state1 = StateTag::from("state1");
        let state2 = StateTag::from("state2");
        LogicMonitorBuilder::new(state1)
            .add_state(state1, &[state2])
            .add_state(state2, &[state1])
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that a new builder has no monitors, a supervisor cycle of 500 ms and an internal cycle of 100 ms.")]
    #[test]
    fn health_monitor_builder_new_succeeds() {
        let health_monitor_builder = HealthMonitorBuilder::new();
        assert!(health_monitor_builder.deadline_monitor_builders.is_empty());
        assert!(health_monitor_builder.heartbeat_monitor_builders.is_empty());
        assert!(health_monitor_builder.logic_monitor_builders.is_empty());
        assert_eq!(health_monitor_builder.supervisor_api_cycle, Duration::from_millis(500));
        assert_eq!(
            health_monitor_builder.internal_processing_cycle,
            Duration::from_millis(100)
        );
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that a deadline, a heartbeat and a logic monitor with different tags build.")]
    #[test]
    fn health_monitor_builder_build_succeeds() {
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let deadline_monitor_builder = def_deadline_monitor_builder();
        let heartbeat_monitor_tag = MonitorTag::from("heartbeat_monitor");
        let heartbeat_monitor_builder = def_heartbeat_monitor_builder();
        let logic_monitor_tag = MonitorTag::from("logic_monitor");
        let logic_monitor_builder = def_logic_monitor_builder();

        let result = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, deadline_monitor_builder)
            .add_heartbeat_monitor(heartbeat_monitor_tag, heartbeat_monitor_builder)
            .add_logic_monitor(logic_monitor_tag, logic_monitor_builder)
            .build();
        assert!(result.is_ok());
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_cycle_multiple")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a supervisor cycle of 123 ms with an internal cycle of 100 ms fails with InvalidArgument.")]
    #[test]
    fn health_monitor_builder_build_invalid_cycles() {
        let result = HealthMonitorBuilder::new()
            .with_supervisor_api_cycle(Duration::from_millis(123))
            .with_internal_processing_cycle(Duration::from_millis(100))
            .build();
        assert!(result.is_err_and(|e| e == HealthMonitorError::InvalidArgument));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_no_monitor")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that a builder without any monitor fails to build.")]
    #[test]
    fn health_monitor_builder_build_no_monitors() {
        let result = HealthMonitorBuilder::new().build();
        assert!(result.is_err_and(|e| e == HealthMonitorError::NoMonitors));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_once")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that a configured deadline monitor can be taken.")]
    #[test]
    fn health_monitor_get_deadline_monitor_available() {
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let deadline_monitor_builder = def_deadline_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, deadline_monitor_builder)
            .build()
            .unwrap();

        let result = health_monitor.get_deadline_monitor(deadline_monitor_tag);
        assert!(result.is_ok());
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_once")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that taking a deadline monitor twice fails.")]
    #[test]
    fn health_monitor_get_deadline_monitor_taken() {
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let deadline_monitor_builder = def_deadline_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, deadline_monitor_builder)
            .build()
            .unwrap();

        let _ = health_monitor.get_deadline_monitor(deadline_monitor_tag);
        let result = health_monitor.get_deadline_monitor(deadline_monitor_tag);
        assert_eq!(result.err(), Some(HealthMonitorError::AlreadyTaken));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_once")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that taking a deadline monitor with an unconfigured tag fails.")]
    #[test]
    fn health_monitor_get_deadline_monitor_unknown() {
        let deadline_monitor_builder = def_deadline_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(MonitorTag::from("deadline_monitor"), deadline_monitor_builder)
            .build()
            .unwrap();

        let result = health_monitor.get_deadline_monitor(MonitorTag::from("undefined_monitor"));
        assert_eq!(result.err(), Some(HealthMonitorError::UnknownTag));
    }

    #[test]
    fn health_monitor_get_deadline_monitor_invalid_state() {
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let deadline_monitor_builder = def_deadline_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, deadline_monitor_builder)
            .build()
            .unwrap();

        // Inject broken state - unreachable otherwise.
        health_monitor.deadline_monitors[0].1 = None;

        let result = health_monitor.get_deadline_monitor(deadline_monitor_tag);
        assert_eq!(result.err(), Some(HealthMonitorError::AlreadyStarted));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_once")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that a configured heartbeat monitor can be taken.")]
    #[test]
    fn health_monitor_get_heartbeat_monitor_available() {
        let heartbeat_monitor_tag = MonitorTag::from("heartbeat_monitor");
        let heartbeat_monitor_builder = def_heartbeat_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_heartbeat_monitor(heartbeat_monitor_tag, heartbeat_monitor_builder)
            .build()
            .unwrap();

        let result = health_monitor.get_heartbeat_monitor(heartbeat_monitor_tag);
        assert!(result.is_ok());
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_once")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that taking a heartbeat monitor twice fails.")]
    #[test]
    fn health_monitor_get_heartbeat_monitor_taken() {
        let heartbeat_monitor_tag = MonitorTag::from("heartbeat_monitor");
        let heartbeat_monitor_builder = def_heartbeat_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_heartbeat_monitor(heartbeat_monitor_tag, heartbeat_monitor_builder)
            .build()
            .unwrap();

        let _ = health_monitor.get_heartbeat_monitor(heartbeat_monitor_tag);
        let result = health_monitor.get_heartbeat_monitor(heartbeat_monitor_tag);
        assert_eq!(result.err(), Some(HealthMonitorError::AlreadyTaken));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_once")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that taking a heartbeat monitor with an unconfigured tag fails.")]
    #[test]
    fn health_monitor_get_heartbeat_monitor_unknown() {
        let heartbeat_monitor_builder = def_heartbeat_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_heartbeat_monitor(MonitorTag::from("heartbeat_monitor"), heartbeat_monitor_builder)
            .build()
            .unwrap();

        let result = health_monitor.get_heartbeat_monitor(MonitorTag::from("undefined_monitor"));
        assert_eq!(result.err(), Some(HealthMonitorError::UnknownTag));
    }

    #[test]
    fn health_monitor_get_heartbeat_monitor_invalid_state() {
        let heartbeat_monitor_tag = MonitorTag::from("heartbeat_monitor");
        let heartbeat_monitor_builder = def_heartbeat_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_heartbeat_monitor(heartbeat_monitor_tag, heartbeat_monitor_builder)
            .build()
            .unwrap();

        // Inject broken state - unreachable otherwise.
        health_monitor.heartbeat_monitors[0].1 = None;

        let result = health_monitor.get_heartbeat_monitor(heartbeat_monitor_tag);
        assert_eq!(result.err(), Some(HealthMonitorError::AlreadyStarted));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_once")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that a configured logic monitor can be taken.")]
    #[test]
    fn health_monitor_get_logic_monitor_available() {
        let logic_monitor_tag = MonitorTag::from("logic_monitor");
        let logic_monitor_builder = def_logic_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_logic_monitor(logic_monitor_tag, logic_monitor_builder)
            .build()
            .unwrap();

        let result = health_monitor.get_logic_monitor(logic_monitor_tag);
        assert!(result.is_ok());
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_once")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that taking a logic monitor twice fails.")]
    #[test]
    fn health_monitor_get_logic_monitor_taken() {
        let logic_monitor_tag = MonitorTag::from("logic_monitor");
        let logic_monitor_builder = def_logic_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_logic_monitor(logic_monitor_tag, logic_monitor_builder)
            .build()
            .unwrap();

        let _ = health_monitor.get_logic_monitor(logic_monitor_tag);
        let result = health_monitor.get_logic_monitor(logic_monitor_tag);
        assert_eq!(result.err(), Some(HealthMonitorError::AlreadyTaken));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_once")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that taking a logic monitor with an unconfigured tag fails.")]
    #[test]
    fn health_monitor_get_logic_monitor_unknown() {
        let logic_monitor_builder = def_logic_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_logic_monitor(MonitorTag::from("logic_monitor"), logic_monitor_builder)
            .build()
            .unwrap();

        let result = health_monitor.get_logic_monitor(MonitorTag::from("undefined_monitor"));
        assert_eq!(result.err(), Some(HealthMonitorError::UnknownTag));
    }

    #[test]
    fn health_monitor_get_logic_monitor_invalid_state() {
        let logic_monitor_tag = MonitorTag::from("logic_monitor");
        let logic_monitor_builder = def_logic_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_logic_monitor(logic_monitor_tag, logic_monitor_builder)
            .build()
            .unwrap();

        // Inject broken state - unreachable otherwise.
        health_monitor.logic_monitors[0].1 = None;

        let result = health_monitor.get_logic_monitor(logic_monitor_tag);
        assert_eq!(result.err(), Some(HealthMonitorError::AlreadyStarted));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_once")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that start succeeds once every monitor is taken.")]
    #[test]
    #[cfg_attr(miri, ignore)]
    fn health_monitor_start_succeeds() {
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let deadline_monitor_builder = def_deadline_monitor_builder();
        let heartbeat_monitor_tag = MonitorTag::from("heartbeat_monitor");
        let heartbeat_monitor_builder = def_heartbeat_monitor_builder();
        let logic_monitor_tag = MonitorTag::from("logic_monitor");
        let logic_monitor_builder = def_logic_monitor_builder();

        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, deadline_monitor_builder)
            .add_heartbeat_monitor(heartbeat_monitor_tag, heartbeat_monitor_builder)
            .add_logic_monitor(logic_monitor_tag, logic_monitor_builder)
            .build()
            .unwrap();

        let _deadline_monitor = health_monitor.get_deadline_monitor(deadline_monitor_tag).unwrap();
        let _heartbeat_monitor = health_monitor.get_heartbeat_monitor(heartbeat_monitor_tag).unwrap();
        let _logic_monitor = health_monitor.get_logic_monitor(logic_monitor_tag).unwrap();

        assert!(health_monitor.start().is_ok());
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_once")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that start fails while the monitors are not taken.")]
    #[test]
    fn health_monitor_start_monitors_not_taken() {
        let deadline_monitor_builder = def_deadline_monitor_builder();
        let heartbeat_monitor_builder = def_heartbeat_monitor_builder();
        let logic_monitor_builder = def_logic_monitor_builder();

        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(MonitorTag::from("deadline_monitor"), deadline_monitor_builder)
            .add_heartbeat_monitor(MonitorTag::from("heartbeat_monitor"), heartbeat_monitor_builder)
            .add_logic_monitor(MonitorTag::from("logic_monitor"), logic_monitor_builder)
            .build()
            .unwrap();

        assert!(health_monitor
            .start()
            .is_err_and(|error| error == HealthMonitorError::NotTaken));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_no_monitor, comp_req__health_monitor__monitor_once, comp_req__health_monitor__dl_failed_reuse, comp_req__health_monitor__lg_invalid_trans, comp_req__health_monitor__lg_unknown_state, comp_req__health_monitor__fail_silent")]
    // #[record_property("TestType", "interface-test")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that every error has the integer value of the C++ error code of the same name.")]
    #[test]
    fn error_values_match_cpp_error_codes() {
        use HealthMonitorError::*;
        // Value 7 of the C++ `ErrorCode` has no Rust error.
        let expected = [
            (UnknownTag, 1),
            (AlreadyTaken, 2),
            (NotTaken, 3),
            (AlreadyStarted, 4),
            (NoMonitors, 5),
            (InvalidArgument, 6),
            (DeadlineFailed, 8),
            (InvalidTransition, 9),
            (InvalidState, 10),
            (SupervisorUnavailable, 11),
        ];
        for (error, value) in expected {
            assert_eq!(error as u32, value);
        }
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_no_monitor, comp_req__health_monitor__monitor_once, comp_req__health_monitor__dl_failed_reuse, comp_req__health_monitor__lg_invalid_trans, comp_req__health_monitor__lg_unknown_state, comp_req__health_monitor__fail_silent")]
    // #[record_property("TestType", "interface-test")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that every error has the message of the C++ error domain.")]
    #[test]
    fn error_messages_match_cpp_error_domain() {
        use HealthMonitorError::*;
        let expected = [
            (UnknownTag, "Unknown tag"),
            (AlreadyTaken, "Already taken"),
            (NotTaken, "Monitor not taken"),
            (AlreadyStarted, "Health monitor already started"),
            (NoMonitors, "No monitors"),
            (InvalidArgument, "Invalid argument"),
            (DeadlineFailed, "Deadline failed"),
            (InvalidTransition, "Invalid transition"),
            (InvalidState, "Invalid state"),
            (SupervisorUnavailable, "Supervisor unavailable"),
        ];
        for (error, text) in expected {
            assert_eq!(error.message(), text);
            assert_eq!(error.to_string(), text);
        }
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_once")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that each getter fails with UnknownTag for the tag of a monitor of another kind.")]
    #[test]
    fn get_monitor_with_a_tag_of_another_kind_fails_with_unknown_tag() {
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let heartbeat_monitor_tag = MonitorTag::from("heartbeat_monitor");
        let logic_monitor_tag = MonitorTag::from("logic_monitor");
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, def_deadline_monitor_builder())
            .add_heartbeat_monitor(heartbeat_monitor_tag, def_heartbeat_monitor_builder())
            .add_logic_monitor(logic_monitor_tag, def_logic_monitor_builder())
            .build()
            .unwrap();

        let unknown_tag = Some(HealthMonitorError::UnknownTag);
        assert_eq!(
            health_monitor.get_deadline_monitor(heartbeat_monitor_tag).err(),
            unknown_tag
        );
        assert_eq!(
            health_monitor.get_deadline_monitor(logic_monitor_tag).err(),
            unknown_tag
        );
        assert_eq!(
            health_monitor.get_heartbeat_monitor(deadline_monitor_tag).err(),
            unknown_tag
        );
        assert_eq!(
            health_monitor.get_heartbeat_monitor(logic_monitor_tag).err(),
            unknown_tag
        );
        assert_eq!(
            health_monitor.get_logic_monitor(deadline_monitor_tag).err(),
            unknown_tag
        );
        assert_eq!(
            health_monitor.get_logic_monitor(heartbeat_monitor_tag).err(),
            unknown_tag
        );
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_once")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that every getter fails with AlreadyStarted after start, whatever the tag.")]
    #[test]
    #[cfg_attr(miri, ignore)]
    fn getters_fail_with_already_started_after_start() {
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, def_deadline_monitor_builder())
            .build()
            .unwrap();
        let _deadline_monitor = health_monitor.get_deadline_monitor(deadline_monitor_tag).unwrap();
        health_monitor.start().unwrap();

        let already_started = Some(HealthMonitorError::AlreadyStarted);
        let unknown_tag = MonitorTag::from("unknown");
        assert_eq!(
            health_monitor.get_deadline_monitor(deadline_monitor_tag).err(),
            already_started
        );
        assert_eq!(health_monitor.get_deadline_monitor(unknown_tag).err(), already_started);
        assert_eq!(health_monitor.get_heartbeat_monitor(unknown_tag).err(), already_started);
        assert_eq!(health_monitor.get_logic_monitor(unknown_tag).err(), already_started);
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_once")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that a start after a successful start fails with AlreadyStarted without connecting.")]
    #[test]
    #[cfg_attr(miri, ignore)]
    fn second_start_fails_with_already_started() {
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, def_deadline_monitor_builder())
            .build()
            .unwrap();
        let _deadline_monitor = health_monitor.get_deadline_monitor(deadline_monitor_tag).unwrap();
        health_monitor.start().unwrap();

        let connects = Arc::new(AtomicUsize::new(0));
        assert_eq!(
            health_monitor.start_with(TestClient::unavailable(&connects)).err(),
            Some(HealthMonitorError::AlreadyStarted)
        );
        assert_eq!(connects.load(Ordering::Acquire), 0);
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_once")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that start fails with NotTaken without connecting while one monitor is untaken.")]
    #[test]
    fn start_fails_with_not_taken_without_connecting() {
        let mut health_monitor = three_monitors();
        let _deadline_monitor = health_monitor
            .get_deadline_monitor(MonitorTag::from("deadline_monitor"))
            .unwrap();
        let _logic_monitor = health_monitor
            .get_logic_monitor(MonitorTag::from("logic_monitor"))
            .unwrap();

        let connects = Arc::new(AtomicUsize::new(0));
        assert_eq!(
            health_monitor.start_with(TestClient::unavailable(&connects)).err(),
            Some(HealthMonitorError::NotTaken)
        );
        assert_eq!(connects.load(Ordering::Acquire), 0);
        assert!(!health_monitor.started);
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_once")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that start succeeds once the monitor that was not taken is taken.")]
    #[test]
    #[cfg_attr(miri, ignore)]
    fn start_can_be_repeated_after_not_taken() {
        let mut health_monitor = three_monitors();
        let _deadline_monitor = health_monitor
            .get_deadline_monitor(MonitorTag::from("deadline_monitor"))
            .unwrap();
        let _logic_monitor = health_monitor
            .get_logic_monitor(MonitorTag::from("logic_monitor"))
            .unwrap();
        assert_eq!(health_monitor.start().err(), Some(HealthMonitorError::NotTaken));

        let _heartbeat_monitor = health_monitor
            .get_heartbeat_monitor(MonitorTag::from("heartbeat_monitor"))
            .unwrap();
        assert!(health_monitor.start().is_ok());
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__fail_silent")]
    // #[record_property("TestType", "fault-injection")]
    // #[record_property("DerivationTechnique", "error-guessing")]
    // #[record_property("Description", "Check that a failed connection returns SupervisorUnavailable, starts no worker and allows a new start with every monitor still taken.")]
    #[test]
    #[cfg_attr(miri, ignore)]
    fn start_connect_failure_returns_supervisor_unavailable_and_allows_a_new_start() {
        let mut health_monitor = three_monitors();
        let _deadline_monitor = health_monitor
            .get_deadline_monitor(MonitorTag::from("deadline_monitor"))
            .unwrap();
        let _heartbeat_monitor = health_monitor
            .get_heartbeat_monitor(MonitorTag::from("heartbeat_monitor"))
            .unwrap();
        let _logic_monitor = health_monitor
            .get_logic_monitor(MonitorTag::from("logic_monitor"))
            .unwrap();

        let connects = Arc::new(AtomicUsize::new(0));
        assert_eq!(
            health_monitor.start_with(TestClient::unavailable(&connects)).err(),
            Some(HealthMonitorError::SupervisorUnavailable)
        );
        assert_eq!(connects.load(Ordering::Acquire), 1);
        assert!(!health_monitor.started);
        // The monitors are still taken, not emptied by the failed start.
        assert_eq!(
            health_monitor
                .get_heartbeat_monitor(MonitorTag::from("heartbeat_monitor"))
                .err(),
            Some(HealthMonitorError::AlreadyTaken)
        );

        assert!(health_monitor.start().is_ok());
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_once")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that start fails with AlreadyStarted after the worker stopped on a monitor failure.")]
    #[test]
    #[cfg_attr(miri, ignore)]
    fn start_after_the_worker_stopped_fails_with_already_started() {
        let logic_monitor_tag = MonitorTag::from("logic_monitor");
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_logic_monitor(logic_monitor_tag, def_logic_monitor_builder())
            .with_internal_processing_cycle(ms(10))
            .with_supervisor_api_cycle(ms(10))
            .build()
            .unwrap();
        let logic_monitor = health_monitor.get_logic_monitor(logic_monitor_tag).unwrap();

        let connects = Arc::new(AtomicUsize::new(0));
        let notifications = Arc::new(AtomicUsize::new(0));
        health_monitor
            .start_with(TestClient::available(&connects, &notifications))
            .unwrap();

        // "state1" allows only "state2", so this transition puts the monitor in a failed state.
        assert!(logic_monitor.transition(StateTag::from("state1")).is_err());

        // The worker stops at the next evaluation.
        // Then the notifications stop.
        std::thread::sleep(ms(100));
        let stopped_at = notifications.load(Ordering::Acquire);
        std::thread::sleep(ms(50));
        assert_eq!(notifications.load(Ordering::Acquire), stopped_at);

        assert_eq!(
            health_monitor
                .start_with(TestClient::available(&connects, &notifications))
                .err(),
            Some(HealthMonitorError::AlreadyStarted)
        );
        assert_eq!(connects.load(Ordering::Acquire), 1);
    }
}
