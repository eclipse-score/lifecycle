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
use crate::common::{MonitorEvalHandle, MonitorEvaluator};
use crate::log::{info, warn};
use crate::supervisor_api_client::SupervisorClient;
use containers::fixed_capacity::FixedCapacityVec;
use core::time::Duration;
use std::sync::{Arc, Condvar, Mutex, PoisonError};
use std::time::Instant;
use thread::{spawn, JoinHandle, ThreadParameters};

pub(super) struct MonitoringLogic<T: SupervisorClient> {
    monitors: FixedCapacityVec<MonitorEvalHandle>,
    client: T,
    last_notification: Instant,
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
            last_notification: Instant::now(),
        }
    }

    fn run(&mut self, hmon_starting_point: Instant) -> bool {
        let mut failed = false;
        for monitor in self.monitors.iter() {
            if !monitor.evaluate(hmon_starting_point) {
                failed = true;
            }
        }

        if failed {
            warn!("One or more monitors reported errors, skipping AliveAPI notification.");
            return false;
        }

        if self.last_notification.elapsed() > self.supervisor_api_cycle {
            self.last_notification = Instant::now();
            self.client.notify_alive();
        }

        true
    }
}

/// Stop request of the worker thread.
/// A request wakes the thread also in the middle of a cycle.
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
    /// Without a cycle end, waits only for the stop request.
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
                    self.condvar
                        .wait_timeout(stop_requested, cycle_end - now)
                        .unwrap_or_else(PoisonError::into_inner)
                        .0
                },
            };
        }
        true
    }
}

/// A struct that manages a unique thread for running monitoring logic periodically.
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
        T: SupervisorClient + Send + 'static,
    {
        let stop = Arc::new(StopSignal::default());
        self.stop = Some(Arc::clone(&stop));
        let interval = self.internal_duration_cycle;

        self.handle = Some(spawn(
            move || {
                info!("Monitoring thread started.");
                let hmon_starting_point = Instant::now();
                let mut cycle_start = hmon_starting_point;

                // TODO Add some checks and log if cyclicly here is not met.
                // The wait ends at the cycle end or on a stop request, also in the middle of a cycle.
                // A cycle that overruns its end does not wait, so the next one starts at once.
                // A cycle end beyond the clock range waits only for the stop request.
                while !stop.wait_until(cycle_start.checked_add(interval)) {
                    cycle_start = Instant::now();
                    if !monitoring_logic.run(hmon_starting_point) {
                        info!("Monitoring logic failed, stopping thread.");
                        break;
                    }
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
    use crate::common::{Monitor, MonitorEvalHandle, MonitorEvaluator, TimeRange};
    use crate::deadline::{DeadlineMonitor, DeadlineMonitorBuilder};
    use crate::protected_memory::ProtectedMemoryAllocator;
    use crate::supervisor_api_client::SupervisorClient;
    use crate::tag::{DeadlineTag, MonitorTag};
    use crate::worker::{MonitoringLogic, UniqueThreadRunner};
    use crate::HealthMonitorError;
    use containers::fixed_capacity::FixedCapacityVec;
    use core::sync::atomic::{AtomicUsize, Ordering};
    use core::time::Duration;
    use std::sync::Arc;
    use std::time::Instant;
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
        fn connect(&mut self) -> Result<(), HealthMonitorError> {
            Ok(())
        }

        fn notify_alive(&self) {
            self.notify_called.fetch_add(1, Ordering::AcqRel);
        }
    }

    fn create_monitor_with_deadlines() -> DeadlineMonitor {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::from("deadline_monitor");
        DeadlineMonitorBuilder::new()
            .add_deadline(
                DeadlineTag::from("deadline_long"),
                TimeRange::new(Duration::from_secs(1), Duration::from_secs(50)),
            )
            .add_deadline(
                DeadlineTag::from("deadline_fast"),
                TimeRange::new(Duration::from_millis(0), Duration::from_millis(50)),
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
            std::thread::sleep(self.duration);
            true
        }
    }

    /// Evaluator that always reports a failure.
    struct FailingEvaluator;

    impl MonitorEvaluator for FailingEvaluator {
        fn evaluate(&self, _hmon_starting_point: Instant) -> bool {
            false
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
            MockSupervisorClient::new(),
        );
        let mut worker = UniqueThreadRunner::new(cycle, ThreadParameters::default());
        worker.start(logic);
        worker
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__alive_withhold")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that a run after a deadline stopped too early returns false and does not notify alive.")]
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
            .get_deadline(DeadlineTag::from("deadline_long"))
            .unwrap();
        let handle = deadline.start().unwrap();

        drop(handle);

        assert!(!logic.run(hmon_starting_point));
        assert_eq!(alive_mock.get_notify_count(), 0);
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that every monitor is evaluated after a monitor reported an error.")]
    #[test]
    fn monitoring_logic_evaluates_every_monitor_after_a_failure() {
        let counting = Arc::new(SlowEvaluator {
            calls: AtomicUsize::new(0),
            duration: Duration::ZERO,
        });
        let alive_mock = MockSupervisorClient::new();

        let mut logic = MonitoringLogic::new(
            {
                let mut vec = FixedCapacityVec::new(2);
                vec.push(MonitorEvalHandle::new(Arc::new(FailingEvaluator))).unwrap();
                vec.push(MonitorEvalHandle::new(Arc::clone(&counting))).unwrap();
                vec
            },
            Duration::from_nanos(0),
            alive_mock.clone(),
        );

        assert!(!logic.run(Instant::now()));
        assert_eq!(counting.calls.load(Ordering::Acquire), 1);
        assert_eq!(alive_mock.get_notify_count(), 0);
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__alive_notify")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a supervisor cycle of zero notifies alive on each of five healthy runs.")]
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
            .get_deadline(DeadlineTag::from("deadline_long"))
            .unwrap();
        let _handle = deadline.start().unwrap();

        assert!(logic.run(hmon_starting_point));
        assert!(logic.run(hmon_starting_point));
        assert!(logic.run(hmon_starting_point));
        assert!(logic.run(hmon_starting_point));
        assert!(logic.run(hmon_starting_point));

        assert_eq!(alive_mock.get_notify_count(), 5);
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__alive_notify")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a healthy run after the supervisor cycle has elapsed notifies alive, five times in a row.")]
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
            .get_deadline(DeadlineTag::from("deadline_long"))
            .unwrap();
        let _handle = deadline.start().unwrap();

        std::thread::sleep(Duration::from_millis(30));
        assert!(logic.run(hmon_starting_point));

        std::thread::sleep(Duration::from_millis(30));
        assert!(logic.run(hmon_starting_point));

        std::thread::sleep(Duration::from_millis(30));
        assert!(logic.run(hmon_starting_point));

        std::thread::sleep(Duration::from_millis(30));
        assert!(logic.run(hmon_starting_point));

        std::thread::sleep(Duration::from_millis(30));
        assert!(logic.run(hmon_starting_point));

        assert_eq!(alive_mock.get_notify_count(), 5);
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__alive_notify, comp_req__health_monitor__cyclic_eval, comp_req__health_monitor__failure_latch, comp_req__health_monitor__alive_withhold")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that the worker notifies alive while a deadline runs and stops notifying for good once the deadline passed its maximum.")]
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
            .get_deadline(DeadlineTag::from("deadline_fast"))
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

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that stopping a worker with a long cycle returns promptly and evaluates nothing.")]
    #[test]
    #[cfg_attr(miri, ignore)]
    fn unique_thread_runner_stops_in_the_middle_of_a_cycle() {
        let evaluator = Arc::new(SlowEvaluator {
            calls: AtomicUsize::new(0),
            duration: Duration::ZERO,
        });
        let mut worker = start_runner(&evaluator, Duration::from_secs(60));
        std::thread::sleep(Duration::from_millis(50)); // Let the thread enter its first cycle.

        let stop_start = Instant::now();
        worker.join();

        assert!(stop_start.elapsed() < Duration::from_secs(5));
        assert_eq!(evaluator.calls.load(Ordering::Acquire), 0);
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "error-guessing")]
    // #[record_property("Description", "Check that an evaluation that overruns the internal cycle neither stops the worker nor corrupts the timing.")]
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

        // Each cycle overruns its 5 ms; a thread that died at the first overrun evaluates once.
        assert!(evaluator.calls.load(Ordering::Acquire) >= 3);
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cyclic_eval")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that a worker whose cycle end lies beyond the clock range does not evaluate and stops at once.")]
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
}
