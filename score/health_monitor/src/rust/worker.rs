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
use crate::common::{timed_wait, Instant, MonitorEvalHandle, MonitorEvaluator};
use crate::log::{info, warn};
use crate::supervisor_api_client::SupervisorClient;
use containers::fixed_capacity::FixedCapacityVec;
use core::time::Duration;
use std::sync::{Arc, Condvar, Mutex, PoisonError};
use thread::{spawn, JoinHandle, ThreadParameters};

pub(super) struct MonitoringLogic<T: SupervisorClient> {
    monitors: FixedCapacityVec<MonitorEvalHandle>,
    client: T,
    supervisor_cycle_start: Instant,
    supervisor_api_cycle: Duration,
}

impl<T: SupervisorClient> MonitoringLogic<T> {
    /// Creates a new MonitoringLogic instance.
    /// # Arguments
    /// * `monitors` - A vector of monitor evaluation handles.
    /// * `supervisor_api_cycle` - Duration between alive notifications to the supervisor.
    /// * `client` - The supervisor client, whose `connect` succeeded.
    pub(super) fn new(
        monitors: FixedCapacityVec<MonitorEvalHandle>,
        supervisor_api_cycle: Duration,
        client: T,
    ) -> Self {
        Self {
            monitors,
            client,
            supervisor_api_cycle,
            supervisor_cycle_start: Instant::now(),
        }
    }

    fn run(&mut self, hmon_starting_point: Instant) -> bool {
        let mut failed = false;
        // Every monitor is evaluated even after a failure, so each failure of the cycle gets a log line.
        for monitor in self.monitors.iter() {
            if !monitor.evaluate(hmon_starting_point) {
                failed = true;
            }
        }

        if failed {
            warn!("One or more monitors reported errors, skipping AliveAPI notification.");
            return false;
        }

        self.notify_alive_if_due(Instant::now());

        true
    }

    /// Notifies alive once per supervisor cycle.
    fn notify_alive_if_due(&mut self, now: Instant) {
        if now.saturating_duration_since(self.supervisor_cycle_start) > self.supervisor_api_cycle {
            self.supervisor_cycle_start += self.supervisor_api_cycle;
            // A run at least one cycle late starts a new grid at `now`, so no catch-up notifications follow.
            if now.saturating_duration_since(self.supervisor_cycle_start) >= self.supervisor_api_cycle {
                self.supervisor_cycle_start = now;
            }
            self.client.notify_alive();
        }
    }
}

/// Returns the cycle end that follows `previous_end`.
/// A `wake` at `previous_end + cycle` or later gives `wake + cycle`, so no catch-up cycles follow.
/// A sum past the clock range gives `None`.
fn next_cycle_end(previous_end: Instant, wake: Instant, cycle: Duration) -> Option<Instant> {
    match previous_end.checked_add(cycle) {
        Some(next_end) if next_end > wake => Some(next_end),
        Some(_) => wake.checked_add(cycle),
        None => None,
    }
}

/// Stop request of the worker thread.
#[derive(Default)]
struct StopSignal {
    stop_requested: Mutex<bool>,
    condvar: Condvar,
}

impl StopSignal {
    /// Creates the signal and uses its mutex and condition variable once.
    /// Where std has no futex backend, such as on QNX, this first use allocates.
    fn new() -> Self {
        let signal = Self::default();
        let guard = signal.stop_requested.lock().unwrap_or_else(PoisonError::into_inner);
        drop(signal.condvar.wait_timeout(guard, Duration::ZERO));
        signal
    }

    fn request_stop(&self) {
        *self.stop_requested.lock().unwrap_or_else(PoisonError::into_inner) = true;
        self.condvar.notify_all();
    }

    /// Waits until `cycle_end` or a stop request, and returns `true` on a stop request.
    /// `None` waits only for the stop request.
    fn wait_until(&self, cycle_end: Option<Instant>) -> bool {
        let guard = self.stop_requested.lock().unwrap_or_else(PoisonError::into_inner);
        let stop_requested = match cycle_end {
            None => self
                .condvar
                .wait_while(guard, |stop_requested| !*stop_requested)
                .unwrap_or_else(PoisonError::into_inner),
            Some(cycle_end) => {
                let timeout = cycle_end.saturating_duration_since(Instant::now());
                timed_wait(timeout, |timeout| {
                    self.condvar
                        .wait_timeout_while(guard, timeout, |stop_requested| !*stop_requested)
                        .unwrap_or_else(PoisonError::into_inner)
                        .0
                })
            },
        };
        *stop_requested
    }
}

/// A struct that manages a unique thread for running monitoring logic periodically.
pub struct UniqueThreadRunner {
    handle: Option<JoinHandle<()>>,
    stop: Arc<StopSignal>,
    internal_duration_cycle: Duration,
    thread_parameters: ThreadParameters,
}

impl UniqueThreadRunner {
    pub(super) fn new(internal_duration_cycle: Duration, thread_parameters: ThreadParameters) -> Self {
        Self {
            handle: None,
            // The signal is created here, so its first use does not happen on the worker thread.
            stop: Arc::new(StopSignal::new()),
            internal_duration_cycle,
            thread_parameters,
        }
    }

    pub(super) fn start<T>(&mut self, mut monitoring_logic: MonitoringLogic<T>)
    where
        T: SupervisorClient + Send + 'static,
    {
        let stop = Arc::clone(&self.stop);
        let interval = self.internal_duration_cycle;

        self.handle = Some(spawn(
            move || {
                info!("Monitoring thread started.");
                let hmon_starting_point = Instant::now();
                let mut cycle_end = hmon_starting_point.checked_add(interval);

                // TODO Add some checks and log if cyclicly here is not met.
                // The wait returns `true` on a stop request, also in the middle of a cycle.
                // A cycle that overruns its end starts the next one at once.
                while !stop.wait_until(cycle_end) {
                    // The read comes before the logic, so an overrun does not delay the next cycle by one more cycle.
                    let wake = Instant::now();
                    if !monitoring_logic.run(hmon_starting_point) {
                        info!("Monitoring logic failed, stopping thread.");
                        break;
                    }
                    cycle_end = cycle_end.and_then(|end| next_cycle_end(end, wake, interval));
                }

                info!("Monitoring thread exiting.");
            },
            self.thread_parameters.clone(),
        ));
    }

    pub fn join(&mut self) {
        self.stop.request_stop();
        if let Some(handle) = self.handle.take() {
            let _ = handle.join();
        }
    }
}

impl Drop for UniqueThreadRunner {
    fn drop(&mut self) {
        self.join();
    }
}

#[allow(dead_code)]
#[derive(Copy, Clone)]
pub(crate) enum Checks {
    WorkerCheckpoint,
}

impl From<Checks> for u32 {
    fn from(value: Checks) -> Self {
        match value {
            Checks::WorkerCheckpoint => 1,
        }
    }
}

#[score_testing_macros::test_mod_with_log]
#[cfg(all(test, not(loom)))]
mod tests {
    use crate::common::{Instant, Monitor, MonitorEvalHandle, MonitorEvaluator, TimeRange};
    use crate::deadline::{DeadlineMonitor, DeadlineMonitorBuilder};
    use crate::error::ErrorCode;
    use crate::mock_time::{sleep, MockClock};
    use crate::protected_memory::ProtectedMemoryAllocator;
    use crate::supervisor_api_client::SupervisorClient;
    use crate::tag::{DeadlineTagView, MonitorTag};
    use crate::worker::{next_cycle_end, MonitoringLogic, UniqueThreadRunner};
    use containers::fixed_capacity::FixedCapacityVec;
    use core::sync::atomic::{AtomicUsize, Ordering};
    use core::time::Duration;
    use std::sync::mpsc::{channel, Sender};
    use std::sync::Arc;
    use thread::ThreadParameters;

    #[derive(Clone)]
    struct MockSupervisorClient {
        pub notify_called: Arc<AtomicUsize>,
    }

    impl MockSupervisorClient {
        pub fn new() -> Self {
            Self {
                notify_called: Arc::new(AtomicUsize::new(0)),
            }
        }

        fn get_notify_count(&self) -> usize {
            self.notify_called.load(Ordering::Acquire)
        }
    }

    impl SupervisorClient for MockSupervisorClient {
        fn connect(&mut self) -> Result<(), ErrorCode> {
            Ok(())
        }

        fn notify_alive(&self) {
            self.notify_called.fetch_add(1, Ordering::AcqRel);
        }
    }

    fn create_monitor_with_deadlines() -> DeadlineMonitor {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::new("deadline_monitor");
        DeadlineMonitorBuilder::new()
            .add_deadline(
                DeadlineTagView::new("deadline_long"),
                TimeRange::from_range(Duration::from_secs(1), Duration::from_secs(50)).unwrap(),
            )
            .add_deadline(
                DeadlineTagView::new("deadline_fast"),
                TimeRange::from_range(Duration::from_millis(0), Duration::from_millis(50)).unwrap(),
            )
            .build(monitor_tag, &allocator)
            .unwrap()
    }

    /// Evaluator that counts its calls and takes `duration` per call.
    struct SlowEvaluator {
        calls: AtomicUsize,
        duration: Duration,
    }

    impl MonitorEvaluator for SlowEvaluator {
        fn evaluate(&self, _hmon_starting_point: Instant) -> bool {
            self.calls.fetch_add(1, Ordering::AcqRel);
            sleep(self.duration);
            true
        }
    }

    /// Evaluator that counts its calls and returns `healthy`.
    struct CountingEvaluator {
        calls: AtomicUsize,
        healthy: bool,
    }

    impl CountingEvaluator {
        fn new(healthy: bool) -> Arc<Self> {
            Arc::new(Self {
                calls: AtomicUsize::new(0),
                healthy,
            })
        }
    }

    impl MonitorEvaluator for CountingEvaluator {
        fn evaluate(&self, _hmon_starting_point: Instant) -> bool {
            self.calls.fetch_add(1, Ordering::AcqRel);
            self.healthy
        }
    }

    /// Creates a logic that evaluates `evaluators` in order, with a supervisor cycle of 500 ms.
    fn create_logic_with_evaluators(
        evaluators: &[Arc<CountingEvaluator>],
        alive_mock: &MockSupervisorClient,
    ) -> MonitoringLogic<MockSupervisorClient> {
        let mut vec = FixedCapacityVec::new(evaluators.len());
        for evaluator in evaluators {
            vec.push(MonitorEvalHandle::new(Arc::clone(evaluator))).unwrap();
        }
        MonitoringLogic::new(vec, Duration::from_millis(500), alive_mock.clone())
    }

    fn start_runner(evaluator: &Arc<SlowEvaluator>, cycle: Duration) -> UniqueThreadRunner {
        let logic = MonitoringLogic::new(
            {
                let mut vec = FixedCapacityVec::new(1);
                vec.push(MonitorEvalHandle::new(Arc::clone(evaluator))).unwrap();
                vec
            },
            Duration::from_millis(1),
            MockSupervisorClient::new(),
        );
        let mut worker = UniqueThreadRunner::new(cycle, ThreadParameters::default());
        worker.start(logic);
        worker
    }

    /// Logic without monitors whose supervisor cycle of 30 ms starts at `base`.
    fn create_logic_with_cycle_start(
        alive_mock: &MockSupervisorClient,
        base: Instant,
    ) -> MonitoringLogic<MockSupervisorClient> {
        let mut logic = MonitoringLogic::new(FixedCapacityVec::new(1), Duration::from_millis(30), alive_mock.clone());
        logic.supervisor_cycle_start = base;
        logic
    }

    #[test]
    fn monitoring_logic_report_error_when_deadline_failed() {
        let deadline_monitor = create_monitor_with_deadlines();
        let alive_mock = MockSupervisorClient::new();
        let hmon_starting_point = Instant::now();

        let mut logic = MonitoringLogic::new(
            {
                let mut vec = FixedCapacityVec::new(2);
                vec.push(deadline_monitor.get_eval_handle()).unwrap();
                vec
            },
            Duration::from_secs(1),
            alive_mock.clone(),
        );

        let mut deadline = deadline_monitor
            .get_deadline(DeadlineTagView::new("deadline_long"))
            .unwrap();
        let handle = deadline.start().unwrap();

        drop(handle);

        assert!(!logic.run(hmon_starting_point));
        assert_eq!(alive_mock.get_notify_count(), 0);
    }

    #[test]
    fn monitoring_logic_evaluates_every_monitor_after_an_error() {
        let evaluators = [
            CountingEvaluator::new(false),
            CountingEvaluator::new(true),
            CountingEvaluator::new(true),
        ];
        let alive_mock = MockSupervisorClient::new();
        let mut logic = create_logic_with_evaluators(&evaluators, &alive_mock);

        assert!(!logic.run(Instant::now()));
        for evaluator in &evaluators {
            assert_eq!(evaluator.calls.load(Ordering::Acquire), 1);
        }
        assert_eq!(alive_mock.get_notify_count(), 0);
    }

    #[test]
    fn monitoring_logic_evaluates_every_monitor_after_an_error_of_the_last_monitor() {
        let evaluators = [
            CountingEvaluator::new(true),
            CountingEvaluator::new(true),
            CountingEvaluator::new(false),
        ];
        let alive_mock = MockSupervisorClient::new();
        let mut logic = create_logic_with_evaluators(&evaluators, &alive_mock);

        assert!(!logic.run(Instant::now()));
        for evaluator in &evaluators {
            assert_eq!(evaluator.calls.load(Ordering::Acquire), 1);
        }
        assert_eq!(alive_mock.get_notify_count(), 0);
    }

    #[test]
    fn monitoring_logic_report_alive_on_each_call_when_no_error() {
        let deadline_monitor = create_monitor_with_deadlines();
        let alive_mock = MockSupervisorClient::new();
        let hmon_starting_point = Instant::now();

        let mut logic = MonitoringLogic::new(
            {
                let mut vec = FixedCapacityVec::new(2);
                vec.push(deadline_monitor.get_eval_handle()).unwrap();
                vec
            },
            Duration::from_nanos(0), // Make sure each call notifies alive
            alive_mock.clone(),
        );

        let mut deadline = deadline_monitor
            .get_deadline(DeadlineTagView::new("deadline_long"))
            .unwrap();
        let _handle = deadline.start().unwrap();

        for _ in 0..5 {
            // Notification needs time to pass, even with zero cycle.
            MockClock::advance(Duration::from_millis(1));
            assert!(logic.run(hmon_starting_point));
        }

        assert_eq!(alive_mock.get_notify_count(), 5);
    }

    #[test]
    fn monitoring_logic_report_alive_respect_cycle() {
        let deadline_monitor = create_monitor_with_deadlines();
        let alive_mock = MockSupervisorClient::new();
        let hmon_starting_point = Instant::now();

        let mut logic = MonitoringLogic::new(
            {
                let mut vec = FixedCapacityVec::new(2);
                vec.push(deadline_monitor.get_eval_handle()).unwrap();
                vec
            },
            Duration::from_millis(30),
            alive_mock.clone(),
        );

        let mut deadline = deadline_monitor
            .get_deadline(DeadlineTagView::new("deadline_long"))
            .unwrap();
        let _handle = deadline.start().unwrap();

        for _ in 0..5 {
            // Notification happens when more than a cycle passed.
            MockClock::advance(Duration::from_millis(31));
            assert!(logic.run(hmon_starting_point));
        }

        assert_eq!(alive_mock.get_notify_count(), 5);
    }

    #[test]
    // Test is flaky for Miri.
    #[cfg_attr(miri, ignore)]
    fn unique_thread_runner_monitoring_works() {
        let deadline_monitor = create_monitor_with_deadlines();

        let alive_mock = MockSupervisorClient::new();

        let logic = MonitoringLogic::new(
            {
                let mut vec = FixedCapacityVec::new(2);
                vec.push(deadline_monitor.get_eval_handle()).unwrap();
                vec
            },
            Duration::from_nanos(0), // Make sure each call notifies alive
            alive_mock.clone(),
        );

        let thread_parameters = ThreadParameters::default();
        let mut worker = UniqueThreadRunner::new(Duration::from_millis(10), thread_parameters);
        worker.start(logic);

        let mut deadline = deadline_monitor
            .get_deadline(DeadlineTagView::new("deadline_fast"))
            .unwrap();

        let handle = deadline.start().unwrap();

        std::thread::sleep(Duration::from_millis(70));

        let current_count = alive_mock.get_notify_count();
        assert!(
            current_count >= 1,
            "Expected at least 1 notify_alive call, got {}",
            current_count
        );

        // We shall not get any new alive calls.
        std::thread::sleep(Duration::from_millis(50));
        assert_eq!(alive_mock.get_notify_count(), current_count);
        handle.stop();
    }

    /// Evaluator that counts its calls and panics at call `panic_at`.
    struct PanickingEvaluator {
        calls: AtomicUsize,
        panic_at: usize,
    }

    impl MonitorEvaluator for PanickingEvaluator {
        fn evaluate(&self, _hmon_starting_point: Instant) -> bool {
            let call = self.calls.fetch_add(1, Ordering::AcqRel) + 1;
            assert_ne!(call, self.panic_at, "injected evaluation panic");
            true
        }
    }

    #[test]
    #[cfg_attr(miri, ignore)]
    fn unique_thread_runner_panic_of_an_evaluation_stops_notifications() {
        const PANIC_AT: usize = 4;
        let evaluator = Arc::new(PanickingEvaluator {
            calls: AtomicUsize::new(0),
            panic_at: PANIC_AT,
        });
        let alive_mock = MockSupervisorClient::new();
        let mut monitors = FixedCapacityVec::new(1);
        monitors.push(MonitorEvalHandle::new(Arc::clone(&evaluator))).unwrap();
        // The supervisor cycle is zero, so each healthy cycle notifies alive.
        let logic = MonitoringLogic::new(monitors, Duration::ZERO, alive_mock.clone());
        let mut worker = UniqueThreadRunner::new(Duration::from_millis(1), ThreadParameters::default());
        worker.start(logic);

        let wait_end = std::time::Instant::now() + Duration::from_secs(5);
        while evaluator.calls.load(Ordering::Acquire) < PANIC_AT && std::time::Instant::now() < wait_end {
            std::thread::sleep(Duration::from_millis(1));
        }
        // A worker that continues runs many cycles in this time.
        std::thread::sleep(Duration::from_millis(100));

        assert_eq!(evaluator.calls.load(Ordering::Acquire), PANIC_AT);
        assert_eq!(alive_mock.get_notify_count(), PANIC_AT - 1);
    }

    #[test]
    #[cfg_attr(miri, ignore)]
    fn unique_thread_runner_stops_in_the_middle_of_a_cycle() {
        let evaluator = Arc::new(SlowEvaluator {
            calls: AtomicUsize::new(0),
            duration: Duration::ZERO,
        });
        let mut worker = start_runner(&evaluator, Duration::from_secs(60));
        std::thread::sleep(Duration::from_millis(50)); // Let the thread enter its first cycle.

        let stop_start = std::time::Instant::now();
        worker.join();

        assert!(stop_start.elapsed() < Duration::from_secs(5));
        assert_eq!(evaluator.calls.load(Ordering::Acquire), 0);
    }

    #[test]
    #[cfg_attr(miri, ignore)]
    fn unique_thread_runner_continues_after_overrun() {
        let evaluator = Arc::new(SlowEvaluator {
            calls: AtomicUsize::new(0),
            duration: Duration::from_millis(20),
        });
        let mut worker = start_runner(&evaluator, Duration::from_millis(5));

        std::thread::sleep(Duration::from_millis(200));
        worker.join();

        // A thread that exits at the first overrun evaluates once.
        assert!(evaluator.calls.load(Ordering::Acquire) >= 3);
    }

    #[test]
    #[cfg_attr(miri, ignore)]
    fn unique_thread_runner_with_cycle_beyond_clock_range_stops() {
        let evaluator = Arc::new(SlowEvaluator {
            calls: AtomicUsize::new(0),
            duration: Duration::ZERO,
        });
        let mut worker = start_runner(&evaluator, Duration::MAX);
        std::thread::sleep(Duration::from_millis(50));

        worker.join();

        assert_eq!(evaluator.calls.load(Ordering::Acquire), 0);
    }

    /// Evaluator that sends the time of each evaluation since the worker start.
    /// Evaluation `n` then takes `durations[n]`, or no time past the end of the list.
    struct TimingEvaluator {
        calls: AtomicUsize,
        times: Sender<Duration>,
        durations: Vec<Duration>,
    }

    impl MonitorEvaluator for TimingEvaluator {
        fn evaluate(&self, hmon_starting_point: Instant) -> bool {
            self.times.send(hmon_starting_point.elapsed()).unwrap();
            let call = self.calls.fetch_add(1, Ordering::AcqRel);
            if let Some(duration) = self.durations.get(call) {
                MockClock::advance(*duration);
            }
            true
        }
    }

    /// Runs a worker with a cycle of 10 ms and returns the times of its first four evaluations in ms.
    /// Evaluation `n` takes `durations_ms[n]`, or no time past the end of the slice.
    fn first_evaluation_times_ms(durations_ms: &[u64]) -> Vec<u128> {
        const EVALUATIONS: usize = 4;
        const RECEIVE_TIMEOUT: Duration = Duration::from_secs(5);
        let (times, received) = channel();
        let evaluator = Arc::new(TimingEvaluator {
            calls: AtomicUsize::new(0),
            times,
            durations: durations_ms.iter().map(|ms| Duration::from_millis(*ms)).collect(),
        });
        let mut monitors = FixedCapacityVec::new(1);
        monitors.push(MonitorEvalHandle::new(evaluator)).unwrap();
        let logic = MonitoringLogic::new(monitors, Duration::from_secs(1), MockSupervisorClient::new());
        let mut worker = UniqueThreadRunner::new(Duration::from_millis(10), ThreadParameters::default());
        worker.start(logic);

        (0..EVALUATIONS)
            .map(|_| received.recv_timeout(RECEIVE_TIMEOUT).unwrap().as_millis())
            .collect()
    }

    #[test]
    #[cfg_attr(miri, ignore)]
    fn unique_thread_runner_evaluation_time_does_not_move_the_cycle() {
        assert_eq!(first_evaluation_times_ms(&[4, 4, 4]), [10, 20, 30, 40]);
    }

    #[test]
    #[cfg_attr(miri, ignore)]
    fn unique_thread_runner_less_than_one_cycle_late_keeps_the_grid() {
        assert_eq!(first_evaluation_times_ms(&[14]), [10, 24, 30, 40]);
    }

    #[test]
    #[cfg_attr(miri, ignore)]
    fn unique_thread_runner_more_than_one_cycle_late_starts_a_new_grid() {
        assert_eq!(first_evaluation_times_ms(&[23]), [10, 33, 43, 53]);
    }

    const GRID_CYCLE: Duration = Duration::from_secs(3600);

    #[test]
    fn next_cycle_end_wake_less_than_one_cycle_late_keeps_the_grid() {
        let previous_end = Instant::now() + 3 * GRID_CYCLE;
        let wake = previous_end + GRID_CYCLE - Duration::from_nanos(1);

        assert_eq!(
            next_cycle_end(previous_end, wake, GRID_CYCLE),
            Some(previous_end + GRID_CYCLE)
        );
    }

    #[test]
    fn next_cycle_end_wake_one_cycle_late_starts_a_new_grid() {
        let previous_end = Instant::now() + 3 * GRID_CYCLE;
        let wake = previous_end + GRID_CYCLE;

        assert_eq!(next_cycle_end(previous_end, wake, GRID_CYCLE), Some(wake + GRID_CYCLE));
    }

    #[test]
    fn next_cycle_end_wake_several_cycles_late_runs_no_catch_up_cycles() {
        let previous_end = Instant::now() + 3 * GRID_CYCLE;
        let wake = previous_end + 3 * GRID_CYCLE + Duration::from_secs(120);

        assert_eq!(next_cycle_end(previous_end, wake, GRID_CYCLE), Some(wake + GRID_CYCLE));
    }

    #[test]
    fn next_cycle_end_after_an_overrun_is_not_after_the_wake_by_more_than_a_cycle() {
        let previous_end = Instant::now() + 3 * GRID_CYCLE;
        let wake = previous_end + GRID_CYCLE / 2;

        assert_eq!(
            next_cycle_end(previous_end, wake, GRID_CYCLE),
            Some(previous_end + GRID_CYCLE)
        );
    }

    #[test]
    fn next_cycle_end_has_a_granularity_of_one_millisecond() {
        let previous_end = Instant::now();

        for cycle_ms in 1..=3 {
            let cycle = Duration::from_millis(cycle_ms);
            assert_eq!(
                next_cycle_end(previous_end, previous_end, cycle),
                Some(previous_end + cycle)
            );
        }
    }

    #[test]
    fn next_cycle_end_beyond_the_clock_range_is_none() {
        let previous_end = Instant::now() + GRID_CYCLE;

        assert_eq!(next_cycle_end(previous_end, previous_end, Duration::MAX), None);
    }

    #[test]
    fn notification_less_than_one_cycle_late_keeps_the_grid() {
        let alive_mock = MockSupervisorClient::new();
        let base = Instant::now();
        let mut logic = create_logic_with_cycle_start(&alive_mock, base);

        logic.notify_alive_if_due(base + Duration::from_millis(31));
        assert_eq!(alive_mock.get_notify_count(), 1);
        // Exactly two cycles after the start.
        logic.notify_alive_if_due(base + Duration::from_millis(60));
        assert_eq!(alive_mock.get_notify_count(), 1);
        // 30 ms after the notification.
        logic.notify_alive_if_due(base + Duration::from_millis(61));
        assert_eq!(alive_mock.get_notify_count(), 2);
    }

    #[test]
    fn notification_several_cycles_late_starts_a_new_grid() {
        let alive_mock = MockSupervisorClient::new();
        let base = Instant::now();
        let mut logic = create_logic_with_cycle_start(&alive_mock, base);

        logic.notify_alive_if_due(base + Duration::from_millis(31));
        assert_eq!(alive_mock.get_notify_count(), 1);
        // More than one cycle late.
        logic.notify_alive_if_due(base + Duration::from_millis(131));
        assert_eq!(alive_mock.get_notify_count(), 2);
        // One cycle after the start of the new grid.
        logic.notify_alive_if_due(base + Duration::from_millis(161));
        assert_eq!(alive_mock.get_notify_count(), 2);
        logic.notify_alive_if_due(base + Duration::from_millis(162));
        assert_eq!(alive_mock.get_notify_count(), 3);
    }

    /// Returns the milliseconds at which a logic with `supervisor_api_cycle` notifies alive in seven runs, one per ms.
    fn notification_times_ms(supervisor_api_cycle: Duration) -> Vec<u64> {
        let alive_mock = MockSupervisorClient::new();
        let base = Instant::now();
        let mut logic = MonitoringLogic::new(FixedCapacityVec::new(1), supervisor_api_cycle, alive_mock.clone());
        (1..=7)
            .filter(|&time_ms| {
                let count = alive_mock.get_notify_count();
                logic.notify_alive_if_due(base + Duration::from_millis(time_ms));
                alive_mock.get_notify_count() > count
            })
            .collect()
    }

    #[test]
    fn supervisor_cycle_has_a_granularity_of_one_millisecond() {
        assert_eq!(notification_times_ms(Duration::from_millis(2)), [3, 5, 7]);
        assert_eq!(notification_times_ms(Duration::from_millis(3)), [4, 7]);
    }
}
