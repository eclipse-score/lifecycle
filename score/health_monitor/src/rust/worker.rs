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
use crate::common::{MonitorEvalHandle, MonitorEvaluationError, MonitorEvaluator};
use crate::log::{info, warn};
use crate::supervisor_api_client::SupervisorAPIClient;
use containers::fixed_capacity::FixedCapacityVec;
use core::sync::atomic::{AtomicBool, Ordering};
use core::time::Duration;
use std::sync::Arc;
use std::time::Instant;
use thread::{spawn, JoinHandle, ThreadParameters};

pub(super) struct MonitoringLogic<T: SupervisorAPIClient> {
    monitors: FixedCapacityVec<MonitorEvalHandle>,
    client: T,
    last_notification: Instant,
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
            last_notification: Instant::now(),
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
            if self.last_notification.elapsed() > self.supervisor_api_cycle {
                self.last_notification = Instant::now();
                self.client.notify_alive();
            }
        } else {
            warn!("One or more monitors reported errors, skipping AliveAPI notification.");
            return false;
        }

        true
    }
}

/// A struct that manages a unique thread for running monitoring logic periodically.
pub struct UniqueThreadRunner {
    handle: Option<JoinHandle<()>>,
    should_stop: Arc<AtomicBool>,
    internal_duration_cycle: Duration,
    thread_parameters: ThreadParameters,
}

impl UniqueThreadRunner {
    pub(super) fn new(internal_duration_cycle: Duration, thread_parameters: ThreadParameters) -> Self {
        Self {
            handle: None,
            should_stop: Arc::new(AtomicBool::new(false)),
            internal_duration_cycle,
            thread_parameters,
        }
    }

    pub(super) fn start<T>(&mut self, mut monitoring_logic: MonitoringLogic<T>)
    where
        T: SupervisorAPIClient + Send + 'static,
    {
        self.handle = Some({
            let should_stop = self.should_stop.clone();
            let interval = self.internal_duration_cycle;

            spawn(
                move || {
                    info!("Monitoring thread started.");
                    let hmon_starting_point = Instant::now();
                    let mut next_sleep_time = interval;

                    // TODO Add some checks and log if cyclicly here is not met.
                    while !should_stop.load(Ordering::Relaxed) {
                        std::thread::sleep(next_sleep_time);

                        let now = Instant::now();

                        if !monitoring_logic.run(hmon_starting_point) {
                            info!("Monitoring logic failed, stopping thread.");
                            break;
                        }

                        next_sleep_time = interval - now.elapsed();
                    }

                    info!("Monitoring thread exiting.");
                },
                self.thread_parameters.clone(),
            )
        });
    }

    pub fn join(&mut self) {
        self.should_stop.store(true, Ordering::Relaxed);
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
    use crate::common::{Monitor, TimeRange};
    use crate::deadline::{DeadlineMonitor, DeadlineMonitorBuilder};
    use crate::protected_memory::ProtectedMemoryAllocator;
    use crate::supervisor_api_client::SupervisorAPIClient;
    use crate::tag::{DeadlineTagView, MonitorTag};
    use crate::worker::{MonitoringLogic, UniqueThreadRunner};
    use containers::fixed_capacity::FixedCapacityVec;
    use core::sync::atomic::{AtomicUsize, Ordering};
    use core::time::Duration;
    use std::sync::Arc;
    use std::time::Instant;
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

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__alive_withhold")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that a run after a deadline stopped too early returns false and does not notify alive.")]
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

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__alive_notify")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a supervisor cycle of zero notifies alive on each of five healthy runs.")]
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

        assert!(logic.run(hmon_starting_point));
        assert!(logic.run(hmon_starting_point));
        assert!(logic.run(hmon_starting_point));
        assert!(logic.run(hmon_starting_point));
        assert!(logic.run(hmon_starting_point));

        assert_eq!(alive_mock.get_notify_count(), 5);
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__alive_notify")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that healthy runs spaced by the supervisor cycle of 30 ms notify alive each time.")]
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

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__alive_notify, comp_req__health_monitor__cyclic_eval, comp_req__health_monitor__failure_latch, comp_req__health_monitor__alive_withhold")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that the worker notifies alive while a deadline runs and stops notifying once the deadline exceeds its maximum.")]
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
}
