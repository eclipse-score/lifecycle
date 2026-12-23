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
use crate::error::ErrorCode;
use crate::heartbeat::{HeartbeatMonitor, HeartbeatMonitorBuilder};
use crate::log::{error, info};
use crate::logic::{LogicMonitor, LogicMonitorBuilder};
use crate::protected_memory::ProtectedMemoryAllocator;
#[cfg(not(feature = "stub_supervisor_api_client"))]
use crate::supervisor_api_client::score_supervisor_api_client::AliveSupervisorClient;
#[cfg(feature = "stub_supervisor_api_client")]
use crate::supervisor_api_client::stub_supervisor_api_client::StubSupervisorClient;
use crate::supervisor_api_client::SupervisorClient;
use crate::tag::{MonitorTag, MonitorTagView};
use crate::worker::{MonitoringLogic, UniqueThreadRunner};
use containers::fixed_capacity::FixedCapacityVec;
use core::time::Duration;
use thread::ThreadParameters;

/// Checks that both cycles are positive whole milliseconds.
/// The supervisor cycle must be a multiple of the internal cycle.
fn check_cycles(supervisor_api_cycle: Duration, internal_processing_cycle: Duration) -> Result<(), ErrorCode> {
    if supervisor_api_cycle.is_zero() || internal_processing_cycle.is_zero() {
        error!(
            "Supervisor API cycle duration {:?} and internal processing cycle interval {:?} must be positive.",
            supervisor_api_cycle, internal_processing_cycle
        );
        return Err(ErrorCode::InvalidArgument);
    }
    // The millisecond arithmetic would truncate a fraction of a millisecond.
    if !is_whole_millis(supervisor_api_cycle) || !is_whole_millis(internal_processing_cycle) {
        error!(
            "Supervisor API cycle duration {:?} and internal processing cycle interval {:?} must be whole milliseconds.",
            supervisor_api_cycle, internal_processing_cycle
        );
        return Err(ErrorCode::InvalidArgument);
    }
    if !supervisor_api_cycle
        .as_millis()
        .is_multiple_of(internal_processing_cycle.as_millis())
    {
        error!(
            "Supervisor API cycle duration {:?} must be a multiple of internal processing cycle interval {:?}",
            supervisor_api_cycle, internal_processing_cycle
        );
        return Err(ErrorCode::InvalidArgument);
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
    pub fn add_deadline_monitor<'a>(
        mut self,
        monitor_tag: impl Into<MonitorTagView<'a>>,
        monitor_builder: DeadlineMonitorBuilder,
    ) -> Self {
        self.add_deadline_monitor_internal(monitor_tag.into(), monitor_builder);
        self
    }

    /// Add a [`HeartbeatMonitor`] for the given [`MonitorTag`].
    ///
    /// - `monitor_tag` - unique tag for the [`HeartbeatMonitor`].
    /// - `monitor_builder` - monitor builder to finalize.
    ///
    /// A tag used by more than one monitor, of any kind, makes [`HealthMonitorBuilder::build`] fail.
    pub fn add_heartbeat_monitor<'a>(
        mut self,
        monitor_tag: impl Into<MonitorTagView<'a>>,
        monitor_builder: HeartbeatMonitorBuilder,
    ) -> Self {
        self.add_heartbeat_monitor_internal(monitor_tag.into(), monitor_builder);
        self
    }

    /// Add a [`LogicMonitor`] for the given [`MonitorTag`].
    ///
    /// - `monitor_tag` - unique tag for the [`LogicMonitor`].
    /// - `monitor_builder` - monitor builder to finalize.
    ///
    /// A tag used by more than one monitor, of any kind, makes [`HealthMonitorBuilder::build`] fail.
    pub fn add_logic_monitor<'a>(
        mut self,
        monitor_tag: impl Into<MonitorTagView<'a>>,
        monitor_builder: LogicMonitorBuilder,
    ) -> Self {
        self.add_logic_monitor_internal(monitor_tag.into(), monitor_builder);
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
    pub fn with_thread_parameters(mut self, thread_parameters: ThreadParameters) -> Self {
        self.with_thread_parameters_internal(thread_parameters);
        self
    }

    /// Build a new [`HealthMonitor`] instance based on provided parameters.
    ///
    /// # Errors
    ///
    /// Returns the error of the first failed check, in this order:
    /// - [`ErrorCode::InvalidArgument`] - a cycle is zero or not whole milliseconds.
    /// - [`ErrorCode::InvalidArgument`] - the supervisor cycle is not a multiple of the internal cycle.
    /// - [`ErrorCode::NoMonitors`] - no monitor was added.
    /// - [`ErrorCode::InvalidArgument`] - a monitor tag repeats or a monitor configuration is invalid.
    ///
    /// Thread parameters are not checked.
    pub fn build(self) -> Result<HealthMonitor, ErrorCode> {
        check_cycles(self.supervisor_api_cycle, self.internal_processing_cycle)?;

        // Check number of monitors.
        let num_monitors = self.deadline_monitor_builders.len()
            + self.heartbeat_monitor_builders.len()
            + self.logic_monitor_builders.len();
        if num_monitors == 0 {
            error!("No monitors have been added. HealthMonitor cannot be created.");
            return Err(ErrorCode::NoMonitors);
        }

        self.check_unique_tags(num_monitors)?;

        // Create allocator.
        let allocator = ProtectedMemoryAllocator {};

        // Create deadline monitors.
        let mut deadline_monitors = Vec::with_capacity(self.deadline_monitor_builders.len());
        for (tag, builder) in self.deadline_monitor_builders {
            let monitor = builder.build(MonitorTag::new(&tag), &allocator)?;
            deadline_monitors.push((tag, Some(MonitorState::Available(monitor))));
        }

        // Create heartbeat monitors.
        let mut heartbeat_monitors = Vec::with_capacity(self.heartbeat_monitor_builders.len());
        for (tag, builder) in self.heartbeat_monitor_builders {
            let monitor = builder.build(MonitorTag::new(&tag), self.internal_processing_cycle, &allocator)?;
            heartbeat_monitors.push((tag, Some(MonitorState::Available(monitor))));
        }

        // Create logic monitors.
        let mut logic_monitors = Vec::with_capacity(self.logic_monitor_builders.len());
        for (tag, builder) in self.logic_monitor_builders {
            let monitor = builder.build(MonitorTag::new(&tag), &allocator)?;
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

    /// Fails with [`ErrorCode::InvalidArgument`] if two monitors of any kind share a tag.
    fn check_unique_tags(&self, num_monitors: usize) -> Result<(), ErrorCode> {
        let tags = self
            .deadline_monitor_builders
            .iter()
            .map(|(tag, _)| tag)
            .chain(self.heartbeat_monitor_builders.iter().map(|(tag, _)| tag))
            .chain(self.logic_monitor_builders.iter().map(|(tag, _)| tag));
        let mut seen: Vec<&MonitorTag> = Vec::with_capacity(num_monitors);
        for tag in tags {
            if seen.contains(&tag) {
                error!("Monitor tag {:?} is used by more than one monitor.", tag);
                return Err(ErrorCode::InvalidArgument);
            }
            seen.push(tag);
        }
        Ok(())
    }

    // Used by FFI and config parsing code which prefer not to move builder instance

    pub(crate) fn add_deadline_monitor_internal(
        &mut self,
        monitor_tag: MonitorTagView<'_>,
        monitor_builder: DeadlineMonitorBuilder,
    ) {
        self.deadline_monitor_builders
            .push((MonitorTag::new(monitor_tag), monitor_builder));
    }

    pub(crate) fn add_heartbeat_monitor_internal(
        &mut self,
        monitor_tag: MonitorTagView<'_>,
        monitor_builder: HeartbeatMonitorBuilder,
    ) {
        self.heartbeat_monitor_builders
            .push((MonitorTag::new(monitor_tag), monitor_builder));
    }

    pub(crate) fn add_logic_monitor_internal(
        &mut self,
        monitor_tag: MonitorTagView<'_>,
        monitor_builder: LogicMonitorBuilder,
    ) {
        self.logic_monitor_builders
            .push((MonitorTag::new(monitor_tag), monitor_builder));
    }

    pub(crate) fn with_supervisor_api_cycle_internal(&mut self, cycle_duration: Duration) {
        self.supervisor_api_cycle = cycle_duration;
    }

    pub(crate) fn with_internal_processing_cycle_internal(&mut self, cycle_duration: Duration) {
        self.internal_processing_cycle = cycle_duration;
    }

    pub(crate) fn with_thread_parameters_internal(&mut self, thread_parameters: ThreadParameters) {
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
    /// Set once the worker runs.
    /// Stays set if the worker stops on a failure.
    started: bool,
}

impl HealthMonitor {
    fn get_monitor<M: Monitor>(
        monitors: &mut [(MonitorTag, MonitorContainer<M>)],
        monitor_tag: MonitorTagView<'_>,
    ) -> Result<M, ErrorCode> {
        // Tags are unique after `HealthMonitorBuilder::build`, so the first match is the only one.
        let (_, monitor_state) = monitors
            .iter_mut()
            .find(|(tag, _)| *tag == monitor_tag)
            .ok_or(ErrorCode::UnknownTag)?;

        match monitor_state.take() {
            Some(MonitorState::Available(monitor)) => {
                monitor_state.replace(MonitorState::Taken(monitor.get_eval_handle()));
                Ok(monitor)
            },
            Some(MonitorState::Taken(handle)) => {
                // Taken handle is inserted back.
                monitor_state.replace(MonitorState::Taken(handle));
                Err(ErrorCode::AlreadyTaken)
            },
            // Only a broken state leaves the container empty.
            None => Err(ErrorCode::AlreadyStarted),
        }
    }

    /// Get and pass ownership of a [`DeadlineMonitor`] for the given [`MonitorTag`].
    ///
    /// - `monitor_tag` - unique tag for the [`DeadlineMonitor`].
    ///
    /// # Errors
    ///
    /// - [`ErrorCode::UnknownTag`] - no deadline monitor has this tag.
    /// - [`ErrorCode::AlreadyTaken`] - the monitor was already returned once.
    /// - [`ErrorCode::AlreadyStarted`] - the health monitor was started.
    pub fn get_deadline_monitor<'a>(
        &mut self,
        monitor_tag: impl Into<MonitorTagView<'a>>,
    ) -> Result<DeadlineMonitor, ErrorCode> {
        if self.started {
            return Err(ErrorCode::AlreadyStarted);
        }
        Self::get_monitor(&mut self.deadline_monitors, monitor_tag.into())
    }

    /// Get and pass ownership of a [`HeartbeatMonitor`] for the given [`MonitorTag`].
    ///
    /// - `monitor_tag` - unique tag for the [`HeartbeatMonitor`].
    ///
    /// # Errors
    ///
    /// - [`ErrorCode::UnknownTag`] - no heartbeat monitor has this tag.
    /// - [`ErrorCode::AlreadyTaken`] - the monitor was already returned once.
    /// - [`ErrorCode::AlreadyStarted`] - the health monitor was started.
    pub fn get_heartbeat_monitor<'a>(
        &mut self,
        monitor_tag: impl Into<MonitorTagView<'a>>,
    ) -> Result<HeartbeatMonitor, ErrorCode> {
        if self.started {
            return Err(ErrorCode::AlreadyStarted);
        }
        Self::get_monitor(&mut self.heartbeat_monitors, monitor_tag.into())
    }

    /// Get and pass ownership of a [`LogicMonitor`] for the given [`MonitorTag`].
    ///
    /// - `monitor_tag` - unique tag for the [`LogicMonitor`].
    ///
    /// # Errors
    ///
    /// - [`ErrorCode::UnknownTag`] - no logic monitor has this tag.
    /// - [`ErrorCode::AlreadyTaken`] - the monitor was already returned once.
    /// - [`ErrorCode::AlreadyStarted`] - the health monitor was started.
    pub fn get_logic_monitor<'a>(
        &mut self,
        monitor_tag: impl Into<MonitorTagView<'a>>,
    ) -> Result<LogicMonitor, ErrorCode> {
        if self.started {
            return Err(ErrorCode::AlreadyStarted);
        }
        Self::get_monitor(&mut self.logic_monitors, monitor_tag.into())
    }

    /// Returns the tag of the first monitor in `entries` that is not taken.
    ///
    /// An empty container is a broken state and counts as not taken.
    fn find_untaken<M>(entries: &[(MonitorTag, MonitorContainer<M>)]) -> Option<&MonitorTag> {
        entries
            .iter()
            .find(|(_, state)| !matches!(state, Some(MonitorState::Taken(_))))
            .map(|(tag, _)| tag)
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
    /// From this point, the health monitor will periodically check monitors and notify the supervisor about system liveness.
    ///
    /// # Notes
    ///
    /// This method shall be called before `Lifecycle.running()`.
    /// Otherwise the supervisor might consider the process not alive.
    ///
    /// Health monitoring logic stops when the [`HealthMonitor`] is dropped.
    ///
    /// # Errors
    ///
    /// - [`ErrorCode::AlreadyStarted`] - an earlier call started the worker, also if the worker stopped on a failure.
    /// - [`ErrorCode::NotTaken`] - a monitor was not taken.
    /// - [`ErrorCode::SupervisorUnavailable`] - the supervisor cannot be reached.
    ///
    /// A failed call changes nothing, so it can be repeated.
    ///
    /// # Panics
    ///
    /// Panics if baselibs `thread::spawn` cannot create the monitoring thread.
    pub fn start(&mut self) -> Result<(), ErrorCode> {
        #[cfg(not(feature = "stub_supervisor_api_client"))]
        let client = AliveSupervisorClient::new();
        #[cfg(feature = "stub_supervisor_api_client")]
        let client = StubSupervisorClient::new();
        self.start_with(client)
    }

    /// Starts like [`HealthMonitor::start`], with `client` as the supervisor client.
    fn start_with<C>(&mut self, mut client: C) -> Result<(), ErrorCode>
    where
        C: SupervisorClient + Send + 'static,
    {
        if self.started {
            return Err(ErrorCode::AlreadyStarted);
        }

        let untaken = Self::find_untaken(&self.deadline_monitors)
            .or_else(|| Self::find_untaken(&self.heartbeat_monitors))
            .or_else(|| Self::find_untaken(&self.logic_monitors));
        if let Some(tag) = untaken {
            error!(
                "All monitors must be taken before starting HealthMonitor but {:?} is not taken.",
                tag
            );
            return Err(ErrorCode::NotTaken);
        }

        client.connect()?;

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
    use crate::error::ErrorCode;
    use crate::health_monitor::HealthMonitorBuilder;
    use crate::heartbeat::HeartbeatMonitorBuilder;
    use crate::logic::LogicMonitorBuilder;
    use crate::supervisor_api_client::SupervisorClient;
    use crate::tag::{DeadlineTagView, MonitorTagView, StateTagView};
    use core::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
    use core::time::Duration;
    use std::sync::mpsc::{channel, Sender};
    use std::sync::Arc;
    use std::time::Instant;
    use thread::ThreadParameters;

    /// Shared state of a test client, which the test keeps after it passes the client to `start_with`.
    #[derive(Clone, Default)]
    struct Probe {
        connects: Arc<AtomicUsize>,
        client_dropped: Arc<AtomicBool>,
    }

    impl Probe {
        fn connects(&self) -> usize {
            self.connects.load(Ordering::Acquire)
        }

        /// Waits up to 5 s until the worker drops its client, which it does when it exits.
        fn wait_for_client_drop(&self) -> bool {
            let deadline = Instant::now() + Duration::from_secs(5);
            while !self.client_dropped.load(Ordering::Acquire) {
                if Instant::now() > deadline {
                    return false;
                }
                std::thread::sleep(Duration::from_millis(1));
            }
            true
        }
    }

    /// A supervisor client that counts its connections and marks its drop in a [`Probe`].
    struct TestClient {
        available: bool,
        probe: Probe,
    }

    impl TestClient {
        /// Returns a client that connects.
        fn available(probe: &Probe) -> Self {
            Self {
                available: true,
                probe: probe.clone(),
            }
        }

        /// Returns a client that fails each connection like an unreachable supervisor.
        fn unavailable(probe: &Probe) -> Self {
            Self {
                available: false,
                probe: probe.clone(),
            }
        }
    }

    impl SupervisorClient for TestClient {
        fn connect(&mut self) -> Result<(), ErrorCode> {
            self.probe.connects.fetch_add(1, Ordering::AcqRel);
            if self.available {
                Ok(())
            } else {
                Err(ErrorCode::SupervisorUnavailable)
            }
        }

        fn notify_alive(&self) {}
    }

    impl Drop for TestClient {
        fn drop(&mut self) {
            self.probe.client_dropped.store(true, Ordering::Release);
        }
    }

    fn def_heartbeat_monitor_builder() -> HeartbeatMonitorBuilder {
        let range = TimeRange::from_range(Duration::from_millis(100), Duration::from_millis(200)).unwrap();
        HeartbeatMonitorBuilder::new(range)
    }

    fn def_deadline_monitor_builder() -> DeadlineMonitorBuilder {
        let range = TimeRange::from_range(Duration::from_millis(100), Duration::from_millis(200)).unwrap();
        DeadlineMonitorBuilder::new().add_deadline("deadline", range)
    }

    /// A builder with one heartbeat monitor and the given cycles.
    fn with_cycles(internal_processing_cycle: Duration, supervisor_api_cycle: Duration) -> HealthMonitorBuilder {
        HealthMonitorBuilder::new()
            .add_heartbeat_monitor("heartbeat_monitor", def_heartbeat_monitor_builder())
            .with_internal_processing_cycle(internal_processing_cycle)
            .with_supervisor_api_cycle(supervisor_api_cycle)
    }

    /// A builder with one logic monitor and both cycles set to `cycle`.
    fn with_long_cycles(cycle: Duration) -> HealthMonitorBuilder {
        HealthMonitorBuilder::new()
            .add_logic_monitor("logic_monitor", def_logic_monitor_builder())
            .with_internal_processing_cycle(cycle)
            .with_supervisor_api_cycle(cycle)
    }

    fn ms(value: u64) -> Duration {
        Duration::from_millis(value)
    }

    fn expect_invalid_argument(builder: HealthMonitorBuilder) {
        assert!(builder.build().is_err_and(|e| e == ErrorCode::InvalidArgument));
    }

    fn def_logic_monitor_builder() -> LogicMonitorBuilder {
        let state1 = StateTagView::new("state1");
        let state2 = StateTagView::new("state2");
        LogicMonitorBuilder::new(state1)
            .add_state(state1, &[state2])
            .add_state(state2, &[state1])
    }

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

    #[test]
    fn health_monitor_builder_default_is_new() {
        let health_monitor_builder = HealthMonitorBuilder::default();
        assert_eq!(health_monitor_builder.supervisor_api_cycle, Duration::from_millis(500));
        assert_eq!(
            health_monitor_builder.internal_processing_cycle,
            Duration::from_millis(100)
        );
    }

    #[test]
    fn health_monitor_builder_with_thread_parameters_succeeds() {
        let deadline_monitor_tag = MonitorTagView::new("deadline_monitor");
        let result = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, def_deadline_monitor_builder())
            .with_thread_parameters(ThreadParameters::default())
            .build();
        assert!(result.is_ok());
    }

    #[test]
    fn health_monitor_builder_build_succeeds() {
        let deadline_monitor_tag = MonitorTagView::new("deadline_monitor");
        let deadline_monitor_builder = def_deadline_monitor_builder();
        let heartbeat_monitor_tag = MonitorTagView::new("heartbeat_monitor");
        let heartbeat_monitor_builder = def_heartbeat_monitor_builder();
        let logic_monitor_tag = MonitorTagView::new("logic_monitor");
        let logic_monitor_builder = def_logic_monitor_builder();

        let result = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, deadline_monitor_builder)
            .add_heartbeat_monitor(heartbeat_monitor_tag, heartbeat_monitor_builder)
            .add_logic_monitor(logic_monitor_tag, logic_monitor_builder)
            .build();
        assert!(result.is_ok());
    }

    #[test]
    fn health_monitor_builder_build_invalid_cycles() {
        let result = HealthMonitorBuilder::new()
            .with_supervisor_api_cycle(Duration::from_millis(123))
            .with_internal_processing_cycle(Duration::from_millis(100))
            .build();
        assert!(result.is_err_and(|e| e == ErrorCode::InvalidArgument));
    }

    #[test]
    fn health_monitor_builder_build_no_monitors() {
        let result = HealthMonitorBuilder::new().build();
        assert!(result.is_err_and(|e| e == ErrorCode::NoMonitors));
    }

    #[test]
    fn build_zero_internal_cycle() {
        expect_invalid_argument(with_cycles(ms(0), ms(100)));
        expect_invalid_argument(with_cycles(ms(0), ms(0)));
    }

    #[test]
    fn build_zero_supervisor_cycle() {
        expect_invalid_argument(with_cycles(ms(100), ms(0)));
    }

    #[test]
    fn build_sub_millisecond_cycles() {
        let just_below_100_ms = Duration::from_micros(99_999);
        expect_invalid_argument(with_cycles(just_below_100_ms, just_below_100_ms));
        expect_invalid_argument(with_cycles(ms(100), Duration::from_micros(100_500)));
        expect_invalid_argument(with_cycles(Duration::from_micros(500), Duration::from_micros(500)));
    }

    #[test]
    fn build_longest_cycles() {
        let longest = Duration::from_secs(u64::MAX);
        assert!(with_long_cycles(longest).build().is_ok());
        assert!(with_cycles(ms(1), longest).build().is_ok());
    }

    #[test]
    fn build_equal_cycles() {
        assert!(with_cycles(ms(100), ms(100)).build().is_ok());
    }

    #[test]
    fn build_cycles_have_a_granularity_of_one_millisecond() {
        assert!(with_cycles(ms(1), ms(1)).build().is_ok());
        assert!(with_cycles(ms(1), ms(3)).build().is_ok());
        expect_invalid_argument(with_cycles(ms(2), ms(3)));
    }

    #[test]
    fn build_supervisor_cycle_shorter_than_internal() {
        expect_invalid_argument(with_cycles(ms(100), ms(50)));
    }

    #[test]
    fn build_cycle_error_comes_before_no_monitors() {
        expect_invalid_argument(HealthMonitorBuilder::new().with_internal_processing_cycle(ms(0)));
    }

    #[test]
    fn build_repeated_tag_of_same_kind() {
        const TAG: MonitorTagView = MonitorTagView::new("monitor");
        expect_invalid_argument(
            HealthMonitorBuilder::new()
                .add_heartbeat_monitor(TAG, def_heartbeat_monitor_builder())
                .add_heartbeat_monitor(TAG, def_heartbeat_monitor_builder()),
        );
        expect_invalid_argument(
            HealthMonitorBuilder::new()
                .add_logic_monitor(TAG, def_logic_monitor_builder())
                .add_logic_monitor(TAG, def_logic_monitor_builder()),
        );
        expect_invalid_argument(
            HealthMonitorBuilder::new()
                .add_deadline_monitor(TAG, def_deadline_monitor_builder())
                .add_deadline_monitor(TAG, def_deadline_monitor_builder()),
        );
    }

    #[test]
    fn build_repeated_tag_of_other_kind() {
        const TAG: MonitorTagView = MonitorTagView::new("monitor");
        expect_invalid_argument(
            HealthMonitorBuilder::new()
                .add_deadline_monitor(TAG, def_deadline_monitor_builder())
                .add_logic_monitor(TAG, def_logic_monitor_builder()),
        );
        expect_invalid_argument(
            HealthMonitorBuilder::new()
                .add_heartbeat_monitor(TAG, def_heartbeat_monitor_builder())
                .add_deadline_monitor(TAG, def_deadline_monitor_builder()),
        );
        expect_invalid_argument(
            HealthMonitorBuilder::new()
                .add_logic_monitor(TAG, def_logic_monitor_builder())
                .add_heartbeat_monitor(TAG, def_heartbeat_monitor_builder()),
        );
    }

    #[test]
    fn build_repeated_tag_with_another_tag_between() {
        const TAG: MonitorTagView = MonitorTagView::new("monitor");
        expect_invalid_argument(
            HealthMonitorBuilder::new()
                .add_heartbeat_monitor(TAG, def_heartbeat_monitor_builder())
                .add_heartbeat_monitor("other_monitor", def_heartbeat_monitor_builder())
                .add_heartbeat_monitor(TAG, def_heartbeat_monitor_builder()),
        );
    }

    #[test]
    fn build_distinct_tags_of_all_kinds_succeeds() {
        let result = HealthMonitorBuilder::new()
            .add_heartbeat_monitor("heartbeat", def_heartbeat_monitor_builder())
            .add_logic_monitor("logic", def_logic_monitor_builder())
            .add_deadline_monitor("deadline", def_deadline_monitor_builder())
            .add_deadline_monitor("other_deadline", def_deadline_monitor_builder())
            .build();
        assert!(result.is_ok());
    }

    #[test]
    fn monitors_are_kept_in_insertion_order() {
        let heartbeat_tags = ["hb_e", "hb_b", "hb_d", "hb_a", "hb_c"].map(MonitorTagView::new);
        let deadline_tags = ["dl_e", "dl_b", "dl_d", "dl_a", "dl_c"].map(MonitorTagView::new);
        let logic_tags = ["lg_e", "lg_b", "lg_d", "lg_a", "lg_c"].map(MonitorTagView::new);
        let mut builder = HealthMonitorBuilder::new();
        for index in 0..heartbeat_tags.len() {
            builder = builder
                .add_heartbeat_monitor(heartbeat_tags[index], def_heartbeat_monitor_builder())
                .add_deadline_monitor(deadline_tags[index], def_deadline_monitor_builder())
                .add_logic_monitor(logic_tags[index], def_logic_monitor_builder());
        }

        let tags: Vec<MonitorTagView> = builder
            .heartbeat_monitor_builders
            .iter()
            .map(|(tag, _)| tag.view())
            .collect();
        assert_eq!(tags, heartbeat_tags);
        let tags: Vec<MonitorTagView> = builder
            .deadline_monitor_builders
            .iter()
            .map(|(tag, _)| tag.view())
            .collect();
        assert_eq!(tags, deadline_tags);
        let tags: Vec<MonitorTagView> = builder
            .logic_monitor_builders
            .iter()
            .map(|(tag, _)| tag.view())
            .collect();
        assert_eq!(tags, logic_tags);

        let health_monitor = builder.build().unwrap();
        let tags: Vec<MonitorTagView> = health_monitor
            .heartbeat_monitors
            .iter()
            .map(|(tag, _)| tag.view())
            .collect();
        assert_eq!(tags, heartbeat_tags);
        let tags: Vec<MonitorTagView> = health_monitor
            .deadline_monitors
            .iter()
            .map(|(tag, _)| tag.view())
            .collect();
        assert_eq!(tags, deadline_tags);
        let tags: Vec<MonitorTagView> = health_monitor
            .logic_monitors
            .iter()
            .map(|(tag, _)| tag.view())
            .collect();
        assert_eq!(tags, logic_tags);
    }

    #[test]
    fn health_monitor_builder_build_empty_deadline_monitor() {
        const TAG: MonitorTagView = MonitorTagView::new("deadline_monitor");
        expect_invalid_argument(HealthMonitorBuilder::new().add_deadline_monitor(TAG, DeadlineMonitorBuilder::new()));
        expect_invalid_argument(
            HealthMonitorBuilder::new()
                .add_heartbeat_monitor("heartbeat_monitor", def_heartbeat_monitor_builder())
                .add_deadline_monitor(TAG, DeadlineMonitorBuilder::new()),
        );
    }

    #[test]
    fn deadline_monitor_hands_out_each_added_deadline() {
        const MONITOR_TAG: MonitorTagView = MonitorTagView::new("deadline_monitor");
        const DEADLINE_A: DeadlineTagView = DeadlineTagView::new("deadline_a");
        const DEADLINE_B: DeadlineTagView = DeadlineTagView::new("deadline_b");
        let range = TimeRange::from_range(ms(100), ms(200)).unwrap();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(
                MONITOR_TAG,
                DeadlineMonitorBuilder::new()
                    .add_deadline(DEADLINE_A, range)
                    .add_deadline(DEADLINE_B, range),
            )
            .build()
            .unwrap();
        let deadline_monitor = health_monitor.get_deadline_monitor(MONITOR_TAG).unwrap();

        assert!(deadline_monitor.get_deadline(DEADLINE_A).is_ok());
        assert!(deadline_monitor.get_deadline(DEADLINE_B).is_ok());
        assert!(deadline_monitor
            .get_deadline("unknown")
            .is_err_and(|e| e == ErrorCode::UnknownTag));
    }

    #[test]
    fn health_monitor_builder_heartbeat_range_error_propagates() {
        // 2 * 10 ms does not exceed the default internal cycle of 100 ms.
        let range = TimeRange::from_range(ms(10), ms(20)).unwrap();
        expect_invalid_argument(
            HealthMonitorBuilder::new().add_heartbeat_monitor("heartbeat_monitor", HeartbeatMonitorBuilder::new(range)),
        );
    }

    #[test]
    fn deadline_monitor_tag_is_the_tag_it_was_added_with() {
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor("deadline_monitor", def_deadline_monitor_builder())
            .build()
            .unwrap();

        let monitor = health_monitor.get_deadline_monitor("deadline_monitor").unwrap();
        assert_eq!(monitor.tag(), MonitorTagView::new("deadline_monitor"));
    }

    #[test]
    fn heartbeat_monitor_tag_is_the_tag_it_was_added_with() {
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_heartbeat_monitor("heartbeat_monitor", def_heartbeat_monitor_builder())
            .build()
            .unwrap();

        let monitor = health_monitor.get_heartbeat_monitor("heartbeat_monitor").unwrap();
        assert_eq!(monitor.tag(), MonitorTagView::new("heartbeat_monitor"));
    }

    #[test]
    fn logic_monitor_tag_is_the_tag_it_was_added_with() {
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_logic_monitor("logic_monitor", def_logic_monitor_builder())
            .build()
            .unwrap();

        let monitor = health_monitor.get_logic_monitor("logic_monitor").unwrap();
        assert_eq!(monitor.tag(), MonitorTagView::new("logic_monitor"));
    }

    #[test]
    fn health_monitor_get_deadline_monitor_available() {
        let deadline_monitor_tag = MonitorTagView::new("deadline_monitor");
        let deadline_monitor_builder = def_deadline_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, deadline_monitor_builder)
            .build()
            .unwrap();

        let result = health_monitor.get_deadline_monitor(deadline_monitor_tag);
        assert!(result.is_ok());
    }

    #[test]
    fn health_monitor_get_deadline_monitor_taken() {
        let deadline_monitor_tag = MonitorTagView::new("deadline_monitor");
        let deadline_monitor_builder = def_deadline_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, deadline_monitor_builder)
            .build()
            .unwrap();

        let _ = health_monitor.get_deadline_monitor(deadline_monitor_tag);
        let result = health_monitor.get_deadline_monitor(deadline_monitor_tag);
        assert!(result.is_err_and(|e| e == ErrorCode::AlreadyTaken));
    }

    #[test]
    fn health_monitor_get_deadline_monitor_unknown() {
        let deadline_monitor_builder = def_deadline_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(MonitorTagView::new("deadline_monitor"), deadline_monitor_builder)
            .build()
            .unwrap();

        let result = health_monitor.get_deadline_monitor(MonitorTagView::new("undefined_monitor"));
        assert!(result.is_err_and(|e| e == ErrorCode::UnknownTag));
    }

    #[test]
    fn health_monitor_get_deadline_monitor_invalid_state() {
        let deadline_monitor_tag = MonitorTagView::new("deadline_monitor");
        let deadline_monitor_builder = def_deadline_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, deadline_monitor_builder)
            .build()
            .unwrap();

        // Inject an empty container, which is a broken state.
        health_monitor.deadline_monitors[0].1 = None;

        let result = health_monitor.get_deadline_monitor(deadline_monitor_tag);
        assert!(result.is_err_and(|e| e == ErrorCode::AlreadyStarted));
    }

    #[test]
    fn health_monitor_get_heartbeat_monitor_available() {
        let heartbeat_monitor_tag = MonitorTagView::new("heartbeat_monitor");
        let heartbeat_monitor_builder = def_heartbeat_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_heartbeat_monitor(heartbeat_monitor_tag, heartbeat_monitor_builder)
            .build()
            .unwrap();

        let result = health_monitor.get_heartbeat_monitor(heartbeat_monitor_tag);
        assert!(result.is_ok());
    }

    #[test]
    fn health_monitor_get_heartbeat_monitor_taken() {
        let heartbeat_monitor_tag = MonitorTagView::new("heartbeat_monitor");
        let heartbeat_monitor_builder = def_heartbeat_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_heartbeat_monitor(heartbeat_monitor_tag, heartbeat_monitor_builder)
            .build()
            .unwrap();

        let _ = health_monitor.get_heartbeat_monitor(heartbeat_monitor_tag);
        let result = health_monitor.get_heartbeat_monitor(heartbeat_monitor_tag);
        assert!(result.is_err_and(|e| e == ErrorCode::AlreadyTaken));
    }

    #[test]
    fn health_monitor_get_heartbeat_monitor_unknown() {
        let heartbeat_monitor_builder = def_heartbeat_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_heartbeat_monitor(MonitorTagView::new("heartbeat_monitor"), heartbeat_monitor_builder)
            .build()
            .unwrap();

        let result = health_monitor.get_heartbeat_monitor(MonitorTagView::new("undefined_monitor"));
        assert!(result.is_err_and(|e| e == ErrorCode::UnknownTag));
    }

    #[test]
    fn health_monitor_get_heartbeat_monitor_invalid_state() {
        let heartbeat_monitor_tag = MonitorTagView::new("heartbeat_monitor");
        let heartbeat_monitor_builder = def_heartbeat_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_heartbeat_monitor(heartbeat_monitor_tag, heartbeat_monitor_builder)
            .build()
            .unwrap();

        // Inject an empty container, which is a broken state.
        health_monitor.heartbeat_monitors[0].1 = None;

        let result = health_monitor.get_heartbeat_monitor(heartbeat_monitor_tag);
        assert!(result.is_err_and(|e| e == ErrorCode::AlreadyStarted));
    }

    #[test]
    fn health_monitor_get_logic_monitor_available() {
        let logic_monitor_tag = MonitorTagView::new("logic_monitor");
        let logic_monitor_builder = def_logic_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_logic_monitor(logic_monitor_tag, logic_monitor_builder)
            .build()
            .unwrap();

        let result = health_monitor.get_logic_monitor(logic_monitor_tag);
        assert!(result.is_ok());
    }

    #[test]
    fn health_monitor_get_logic_monitor_taken() {
        let logic_monitor_tag = MonitorTagView::new("logic_monitor");
        let logic_monitor_builder = def_logic_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_logic_monitor(logic_monitor_tag, logic_monitor_builder)
            .build()
            .unwrap();

        let _ = health_monitor.get_logic_monitor(logic_monitor_tag);
        let result = health_monitor.get_logic_monitor(logic_monitor_tag);
        assert!(result.is_err_and(|e| e == ErrorCode::AlreadyTaken));
    }

    #[test]
    fn health_monitor_get_logic_monitor_unknown() {
        let logic_monitor_builder = def_logic_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_logic_monitor(MonitorTagView::new("logic_monitor"), logic_monitor_builder)
            .build()
            .unwrap();

        let result = health_monitor.get_logic_monitor(MonitorTagView::new("undefined_monitor"));
        assert!(result.is_err_and(|e| e == ErrorCode::UnknownTag));
    }

    #[test]
    fn health_monitor_get_logic_monitor_invalid_state() {
        let logic_monitor_tag = MonitorTagView::new("logic_monitor");
        let logic_monitor_builder = def_logic_monitor_builder();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_logic_monitor(logic_monitor_tag, logic_monitor_builder)
            .build()
            .unwrap();

        // Inject an empty container, which is a broken state.
        health_monitor.logic_monitors[0].1 = None;

        let result = health_monitor.get_logic_monitor(logic_monitor_tag);
        assert!(result.is_err_and(|e| e == ErrorCode::AlreadyStarted));
    }

    #[test]
    #[cfg_attr(miri, ignore)]
    fn health_monitor_start_succeeds() {
        let deadline_monitor_tag = MonitorTagView::new("deadline_monitor");
        let deadline_monitor_builder = def_deadline_monitor_builder();
        let heartbeat_monitor_tag = MonitorTagView::new("heartbeat_monitor");
        let heartbeat_monitor_builder = def_heartbeat_monitor_builder();
        let logic_monitor_tag = MonitorTagView::new("logic_monitor");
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

    #[test]
    #[cfg_attr(miri, ignore)]
    fn health_monitor_start_twice() {
        let deadline_monitor_tag = MonitorTagView::new("deadline_monitor");
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, def_deadline_monitor_builder())
            .build()
            .unwrap();
        let _deadline_monitor = health_monitor.get_deadline_monitor(deadline_monitor_tag).unwrap();
        health_monitor.start().unwrap();

        let result = health_monitor.start();
        assert!(result.is_err_and(|e| e == ErrorCode::AlreadyStarted));
    }

    #[test]
    #[cfg_attr(miri, ignore)]
    fn health_monitor_get_monitor_after_start() {
        let deadline_monitor_tag = MonitorTagView::new("deadline_monitor");
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, def_deadline_monitor_builder())
            .build()
            .unwrap();
        let _deadline_monitor = health_monitor.get_deadline_monitor(deadline_monitor_tag).unwrap();
        health_monitor.start().unwrap();

        let result = health_monitor.get_deadline_monitor(deadline_monitor_tag);
        assert!(result.is_err_and(|e| e == ErrorCode::AlreadyStarted));
    }

    #[test]
    fn health_monitor_start_monitors_not_taken() {
        let deadline_monitor_builder = def_deadline_monitor_builder();
        let heartbeat_monitor_builder = def_heartbeat_monitor_builder();
        let logic_monitor_builder = def_logic_monitor_builder();

        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(MonitorTagView::new("deadline_monitor"), deadline_monitor_builder)
            .add_heartbeat_monitor(MonitorTagView::new("heartbeat_monitor"), heartbeat_monitor_builder)
            .add_logic_monitor(MonitorTagView::new("logic_monitor"), logic_monitor_builder)
            .build()
            .unwrap();

        let result = health_monitor.start();
        assert!(result.is_err_and(|e| e == ErrorCode::NotTaken));
    }

    #[test]
    fn get_monitor_with_a_tag_of_another_kind_fails_with_unknown_tag() {
        let deadline_monitor_tag = MonitorTagView::new("deadline_monitor");
        let heartbeat_monitor_tag = MonitorTagView::new("heartbeat_monitor");
        let logic_monitor_tag = MonitorTagView::new("logic_monitor");
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, def_deadline_monitor_builder())
            .add_heartbeat_monitor(heartbeat_monitor_tag, def_heartbeat_monitor_builder())
            .add_logic_monitor(logic_monitor_tag, def_logic_monitor_builder())
            .build()
            .unwrap();

        for tag in [heartbeat_monitor_tag, logic_monitor_tag] {
            let result = health_monitor.get_deadline_monitor(tag);
            assert!(result.is_err_and(|e| e == ErrorCode::UnknownTag));
        }
        for tag in [deadline_monitor_tag, logic_monitor_tag] {
            let result = health_monitor.get_heartbeat_monitor(tag);
            assert!(result.is_err_and(|e| e == ErrorCode::UnknownTag));
        }
        for tag in [deadline_monitor_tag, heartbeat_monitor_tag] {
            let result = health_monitor.get_logic_monitor(tag);
            assert!(result.is_err_and(|e| e == ErrorCode::UnknownTag));
        }
    }

    #[test]
    #[cfg_attr(miri, ignore)]
    fn getters_fail_with_already_started_after_start() {
        let deadline_monitor_tag = MonitorTagView::new("deadline_monitor");
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, def_deadline_monitor_builder())
            .build()
            .unwrap();
        let _deadline_monitor = health_monitor.get_deadline_monitor(deadline_monitor_tag).unwrap();
        health_monitor.start().unwrap();

        for tag in [deadline_monitor_tag, MonitorTagView::new("unknown")] {
            let result = health_monitor.get_deadline_monitor(tag);
            assert!(result.is_err_and(|e| e == ErrorCode::AlreadyStarted));
            let result = health_monitor.get_heartbeat_monitor(tag);
            assert!(result.is_err_and(|e| e == ErrorCode::AlreadyStarted));
            let result = health_monitor.get_logic_monitor(tag);
            assert!(result.is_err_and(|e| e == ErrorCode::AlreadyStarted));
        }
        assert!(health_monitor.start().is_err_and(|e| e == ErrorCode::AlreadyStarted));
    }

    #[test]
    #[cfg_attr(miri, ignore)]
    fn start_can_be_repeated_after_not_taken() {
        let deadline_monitor_tag = MonitorTagView::new("deadline_monitor");
        let heartbeat_monitor_tag = MonitorTagView::new("heartbeat_monitor");
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, def_deadline_monitor_builder())
            .add_heartbeat_monitor(heartbeat_monitor_tag, def_heartbeat_monitor_builder())
            .build()
            .unwrap();
        let _deadline_monitor = health_monitor.get_deadline_monitor(deadline_monitor_tag).unwrap();
        assert!(health_monitor.start().is_err_and(|e| e == ErrorCode::NotTaken));

        let _heartbeat_monitor = health_monitor.get_heartbeat_monitor(heartbeat_monitor_tag).unwrap();
        assert!(health_monitor.start().is_ok());
    }

    #[test]
    fn start_fails_with_not_taken_without_connecting() {
        let deadline_monitor_tag = MonitorTagView::new("deadline_monitor");
        let logic_monitor_tag = MonitorTagView::new("logic_monitor");
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, def_deadline_monitor_builder())
            .add_heartbeat_monitor("heartbeat_monitor", def_heartbeat_monitor_builder())
            .add_logic_monitor(logic_monitor_tag, def_logic_monitor_builder())
            .build()
            .unwrap();
        let _deadline_monitor = health_monitor.get_deadline_monitor(deadline_monitor_tag).unwrap();
        let _logic_monitor = health_monitor.get_logic_monitor(logic_monitor_tag).unwrap();

        let probe = Probe::default();
        let result = health_monitor.start_with(TestClient::unavailable(&probe));
        assert!(result.is_err_and(|e| e == ErrorCode::NotTaken));
        assert_eq!(probe.connects(), 0);
        assert!(!health_monitor.started);
    }

    #[test]
    #[cfg_attr(miri, ignore)]
    fn start_connect_failure_returns_supervisor_unavailable_and_allows_a_new_start() {
        let deadline_monitor_tag = MonitorTagView::new("deadline_monitor");
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, def_deadline_monitor_builder())
            .build()
            .unwrap();
        let _deadline_monitor = health_monitor.get_deadline_monitor(deadline_monitor_tag).unwrap();

        let probe = Probe::default();
        let result = health_monitor.start_with(TestClient::unavailable(&probe));
        assert!(result.is_err_and(|e| e == ErrorCode::SupervisorUnavailable));
        assert_eq!(probe.connects(), 1);
        assert!(!health_monitor.started);
        let result = health_monitor.get_deadline_monitor(deadline_monitor_tag);
        assert!(result.is_err_and(|e| e == ErrorCode::AlreadyTaken));

        assert!(health_monitor.start().is_ok());
    }

    #[test]
    #[cfg_attr(miri, ignore)]
    fn start_twice_does_not_connect_again() {
        let deadline_monitor_tag = MonitorTagView::new("deadline_monitor");
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_deadline_monitor(deadline_monitor_tag, def_deadline_monitor_builder())
            .build()
            .unwrap();
        let _deadline_monitor = health_monitor.get_deadline_monitor(deadline_monitor_tag).unwrap();

        let probe = Probe::default();
        assert!(health_monitor.start_with(TestClient::available(&probe)).is_ok());
        let result = health_monitor.start_with(TestClient::available(&probe));
        assert!(result.is_err_and(|e| e == ErrorCode::AlreadyStarted));
        assert_eq!(probe.connects(), 1);
    }

    #[test]
    #[cfg_attr(miri, ignore)]
    fn start_after_the_worker_stopped_fails_with_already_started() {
        let logic_monitor_tag = MonitorTagView::new("logic_monitor");
        let mut health_monitor = with_long_cycles(ms(10)).build().unwrap();
        let logic_monitor = health_monitor.get_logic_monitor(logic_monitor_tag).unwrap();

        let probe = Probe::default();
        assert!(health_monitor.start_with(TestClient::available(&probe)).is_ok());

        // "state1" allows only "state2", so the logic monitor fails and the worker stops at its next evaluation.
        assert!(logic_monitor.transition(StateTagView::new("state1")).is_err());
        assert!(probe.wait_for_client_drop());

        let result = health_monitor.start_with(TestClient::available(&probe));
        assert!(result.is_err_and(|e| e == ErrorCode::AlreadyStarted));
        let result = health_monitor.get_logic_monitor(logic_monitor_tag);
        assert!(result.is_err_and(|e| e == ErrorCode::AlreadyStarted));
        assert_eq!(probe.connects(), 1);
    }

    /// A supervisor client that reads the clock of the worker thread at each notification and sends the time.
    struct TimingClient {
        times: Sender<crate::common::Instant>,
    }

    impl SupervisorClient for TimingClient {
        fn connect(&mut self) -> Result<(), ErrorCode> {
            Ok(())
        }

        fn notify_alive(&self) {
            self.times.send(crate::common::Instant::now()).unwrap();
        }
    }

    #[test]
    #[cfg_attr(miri, ignore)]
    fn start_evaluates_with_the_configured_internal_cycle() {
        // The first supervisor cycle starts on the clock of the thread that starts the monitor.
        // On a new thread that clock is at zero, like the clock of the worker thread.
        std::thread::spawn(|| {
            let clock_start = crate::common::Instant::now();
            let (times, received) = channel();
            let mut health_monitor = HealthMonitorBuilder::new()
                .add_logic_monitor("logic_monitor", def_logic_monitor_builder())
                .with_internal_processing_cycle(ms(10))
                .with_supervisor_api_cycle(ms(30))
                .build()
                .unwrap();
            let _logic_monitor = health_monitor.get_logic_monitor("logic_monitor").unwrap();
            health_monitor.start_with(TimingClient { times }).unwrap();

            // An evaluation notifies only after more than one supervisor cycle, so the first notification is at 40 ms.
            for expected in [ms(40), ms(70)] {
                let time = received.recv_timeout(Duration::from_secs(5)).unwrap();
                assert_eq!(time - clock_start, expected);
            }
        })
        .join()
        .unwrap();
    }
}
