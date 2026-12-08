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
use crate::common::{timed_wait, Instant, MonitorEvalHandle, MonitorEvaluationError, MonitorEvaluator};
use crate::log::{info, warn};
use crate::supervisor_api_client::SupervisorAPIClient;
use containers::fixed_capacity::FixedCapacityVec;
use core::time::Duration;
use std::sync::{Arc, Condvar, Mutex, PoisonError};
use thread::{spawn, JoinHandle, ThreadParameters};

pub(super) struct MonitoringLogic<T: SupervisorAPIClient> {
    monitors: FixedCapacityVec<MonitorEvalHandle>,
    client: T,
    supervisor_cycle_start: Instant,
    supervisor_api_cycle: Duration,
}

impl<T: SupervisorAPIClient> MonitoringLogic<T> {
    /// Creates a new MonitoringLogic instance.
    /// # Arguments
    /// * `monitors` - A vector of monitor evaluation handles.
    /// * `supervisor_api_cycle` - Duration between alive notifications to the supervisor.
    /// * `client` - An implementation of the SupervisorAPIClient trait.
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
        let mut has_any_error = false;

        for monitor in self.monitors.iter() {
            monitor.evaluate(hmon_starting_point, &mut |monitor_tag, error| {
                has_any_error = true;

                match error {
                    MonitorEvaluationError::Deadline(deadline_evaluation_error) => {
                        warn!(
                            "Deadline monitor with tag {:?} reported error: {:?}.",
                            monitor_tag, deadline_evaluation_error
                        )
                    },
                    MonitorEvaluationError::Heartbeat(heartbeat_evaluation_error) => {
                        warn!(
                            "Heartbeat monitor with tag {:?} reported error: {:?}.",
                            monitor_tag, heartbeat_evaluation_error
                        )
                    },
                    MonitorEvaluationError::Logic(logic_evaluation_error) => {
                        warn!(
                            "Logic monitor with tag {:?} reported error: {:?}.",
                            monitor_tag, logic_evaluation_error
                        )
                    },
                }
            });
        }

        if !has_any_error {
            self.notify_alive_if_due(Instant::now());
        } else {
            warn!("One or more monitors reported errors, skipping AliveAPI notification.");
            return false;
        }

        true
    }

    /// Notifies alive if more than one supervisor cycle passed since the start of the current cycle.
    /// A notification less than one cycle late does not delay the start of the next cycle.
    /// A notification one cycle late or more starts a new cycle at `now`, so no catch-up notifications follow.
    fn notify_alive_if_due(&mut self, now: Instant) {
        if now.saturating_duration_since(self.supervisor_cycle_start) > self.supervisor_api_cycle {
            // No overflow: the sum is before `now`.
            self.supervisor_cycle_start += self.supervisor_api_cycle;
            if now.saturating_duration_since(self.supervisor_cycle_start) >= self.supervisor_api_cycle {
                self.supervisor_cycle_start = now;
            }
            self.client.notify_alive();
        }
    }
}

/// Returns the cycle end that follows `previous_end`.
/// Returns `previous_end + cycle` if that is after `wake`, so a wake less than one cycle late keeps the grid.
/// Otherwise returns `wake + cycle`, so no catch-up cycles follow.
/// Returns `None` where the sum is beyond the clock range.
fn next_cycle_end(previous_end: Instant, wake: Instant, cycle: Duration) -> Option<Instant> {
    match previous_end.checked_add(cycle) {
        Some(next_end) if next_end > wake => Some(next_end),
        Some(_) => wake.checked_add(cycle),
        None => None,
    }
}

/// Stop request of the worker thread.
/// A request wakes the thread, even in the middle of a cycle.
#[derive(Default)]
struct StopSignal {
    stop_requested: Mutex<bool>,
    condvar: Condvar,
}

impl StopSignal {
    fn request_stop(&self) {
        *self.stop_requested.lock().unwrap_or_else(PoisonError::into_inner) = true;
        self.condvar.notify_all();
    }

    /// Waits until `cycle_end` or a stop request and returns `true` on a stop request.
    /// Without a cycle end, it waits only for the stop request.
    fn wait_until(&self, cycle_end: Option<Instant>) -> bool {
        let mut stop_requested = self.stop_requested.lock().unwrap_or_else(PoisonError::into_inner);
        // The loop also covers spurious wake-ups.
        while !*stop_requested {
            stop_requested = match cycle_end {
                None => self
                    .condvar
                    .wait(stop_requested)
                    .unwrap_or_else(PoisonError::into_inner),
                Some(cycle_end) => {
                    let now = Instant::now();
                    if now >= cycle_end {
                        return false;
                    }
                    timed_wait(cycle_end - now, |timeout| {
                        self.condvar
                            .wait_timeout(stop_requested, timeout)
                            .unwrap_or_else(PoisonError::into_inner)
                            .0
                    })
                },
            };
        }
        true
    }
}

/// Runs monitoring logic periodically on one dedicated thread.
pub struct UniqueThreadRunner {
    handle: Option<JoinHandle<()>>,
    stop: Option<Arc<StopSignal>>,
    internal_duration_cycle: Duration,
    thread_parameters: ThreadParameters,
}

impl UniqueThreadRunner {
    pub(super) fn new(internal_duration_cycle: Duration, thread_parameters: ThreadParameters) -> Self {
        Self {
            handle: None,
            stop: None,
            internal_duration_cycle,
            thread_parameters,
        }
    }

    pub(super) fn start<T>(&mut self, mut monitoring_logic: MonitoringLogic<T>)
    where
        T: SupervisorAPIClient + Send + 'static,
    {
        let stop = Arc::new(StopSignal::default());
        self.stop = Some(Arc::clone(&stop));
        let interval = self.internal_duration_cycle;

        self.handle = Some(spawn(
            move || {
                info!("Monitoring thread started.");
                let hmon_starting_point = Instant::now();
                let mut cycle_end = hmon_starting_point.checked_add(interval);

                // TODO Add some checks and log if cyclicly here is not met.
                // The wait ends at the cycle end or on a stop request, even in the middle of a cycle.
                // A cycle that overruns its end does not wait, so the next one starts at once.
                // Without a cycle end (beyond the clock range), the wait lasts until a stop request.
                while !stop.wait_until(cycle_end) {
                    // The clock is read before the logic runs, so an overrun does not add a second cycle of delay.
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
        if let Some(stop) = self.stop.take() {
            stop.request_stop();
        }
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
    use crate::common::{Instant, Monitor, MonitorEvalHandle, MonitorEvaluationError, MonitorEvaluator, TimeRange};
    use crate::deadline::{DeadlineMonitor, DeadlineMonitorBuilder};
    use crate::mock_time::{sleep, MockClock};
    use crate::protected_memory::ProtectedMemoryAllocator;
    use crate::supervisor_api_client::SupervisorAPIClient;
    use crate::tag::{DeadlineTagView, MonitorTag};
    use crate::worker::{next_cycle_end, MonitoringLogic, UniqueThreadRunner};
    use containers::fixed_capacity::FixedCapacityVec;
    use core::sync::atomic::{AtomicUsize, Ordering};
    use core::time::Duration;
    use std::sync::Arc;
    use thread::ThreadParameters;

    #[derive(Clone)]
    struct MockSupervisorAPIClient {
        pub notify_called: Arc<AtomicUsize>,
    }

    impl MockSupervisorAPIClient {
        pub fn new() -> Self {
            Self {
                notify_called: Arc::new(AtomicUsize::new(0)),
            }
        }

        fn get_notify_count(&self) -> usize {
            self.notify_called.load(Ordering::Acquire)
        }
    }

    impl SupervisorAPIClient for MockSupervisorAPIClient {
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
                TimeRange::new(Duration::from_secs(1), Duration::from_secs(50)),
            )
            .add_deadline(
                DeadlineTagView::new("deadline_fast"),
                TimeRange::new(Duration::from_millis(0), Duration::from_millis(50)),
            )
            .build(monitor_tag, &allocator)
    }

    /// Evaluator that counts its calls and takes `duration` per call.
    struct SlowEvaluator {
        calls: AtomicUsize,
        duration: Duration,
    }

    impl MonitorEvaluator for SlowEvaluator {
        fn evaluate(
            &self,
            _hmon_starting_point: Instant,
            _on_error: &mut dyn FnMut(&MonitorTag, MonitorEvaluationError),
        ) {
            self.calls.fetch_add(1, Ordering::AcqRel);
            sleep(self.duration);
        }
    }

    fn start_runner(evaluator: &Arc<SlowEvaluator>, cycle: Duration) -> UniqueThreadRunner {
        let logic = MonitoringLogic::new(
            {
                let mut vec = FixedCapacityVec::new(1);
                vec.push(MonitorEvalHandle::new(Arc::clone(evaluator))).unwrap();
                vec
            },
            Duration::from_millis(1),
            MockSupervisorAPIClient::new(),
        );
        let mut worker = UniqueThreadRunner::new(cycle, ThreadParameters::default());
        worker.start(logic);
        worker
    }

    /// Logic without monitors whose supervisor cycle of 30 ms starts at `base`.
    fn create_logic_with_cycle_start(
        alive_mock: &MockSupervisorAPIClient,
        base: Instant,
    ) -> MonitoringLogic<MockSupervisorAPIClient> {
        let mut logic = MonitoringLogic::new(FixedCapacityVec::new(1), Duration::from_millis(30), alive_mock.clone());
        logic.supervisor_cycle_start = base;
        logic
    }

    #[test]
    fn monitoring_logic_report_error_when_deadline_failed() {
        let deadline_monitor = create_monitor_with_deadlines();
        let alive_mock = MockSupervisorAPIClient::new();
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
    fn monitoring_logic_report_alive_on_each_call_when_no_error() {
        let deadline_monitor = create_monitor_with_deadlines();
        let alive_mock = MockSupervisorAPIClient::new();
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
        let alive_mock = MockSupervisorAPIClient::new();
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

        let alive_mock = MockSupervisorAPIClient::new();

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

        // Each cycle overruns its 5 ms. A thread that exited at the first overrun evaluates once.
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
    fn next_cycle_end_beyond_the_clock_range_is_none() {
        let previous_end = Instant::now() + GRID_CYCLE;

        assert_eq!(next_cycle_end(previous_end, previous_end, Duration::MAX), None);
    }

    #[test]
    fn notification_less_than_one_cycle_late_keeps_the_grid() {
        let alive_mock = MockSupervisorAPIClient::new();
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
        let alive_mock = MockSupervisorAPIClient::new();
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
}
