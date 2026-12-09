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
use crate::common::{duration_to_int, Monitor, MonitorEvalHandle, MonitorEvaluationError, MonitorEvaluator, TimeRange};
use crate::deadline::common::{DeadlineTemplate, StateIndex};
use crate::deadline::deadline_state::{DeadlineState, DeadlineStateSnapshot};
use crate::error::ErrorCode;
use crate::log::{error, warn, ScoreDebug};
use crate::protected_memory::ProtectedMemoryAllocator;
use crate::tag::{DeadlineTag, DeadlineTagView, MonitorTag, MonitorTagView};
use core::hash::Hash;
use std::collections::HashMap;
use std::sync::Arc;
use std::time::Instant;

/// Deadline evaluation errors.
#[derive(Debug, PartialEq, Eq, Clone, Copy, Hash, ScoreDebug)]
pub(crate) enum DeadlineEvaluationError {
    /// Finished too early.
    TooEarly,
    /// Finished too late.
    TooLate,
}

/// Builder for [`DeadlineMonitor`].
#[derive(Debug, Default)]
pub struct DeadlineMonitorBuilder {
    deadlines: HashMap<DeadlineTag, TimeRange>,
}

impl DeadlineMonitorBuilder {
    /// Creates a new DeadlineMonitorBuilder
    pub fn new() -> Self {
        Self {
            deadlines: HashMap::new(),
        }
    }

    /// Adds a deadline with the given tag and duration range to the monitor.
    pub fn add_deadline<'a>(mut self, deadline_tag: impl Into<DeadlineTagView<'a>>, range: TimeRange) -> Self {
        self.add_deadline_internal(deadline_tag.into(), range);
        self
    }

    /// Builds the DeadlineMonitor with the configured deadlines.
    pub(crate) fn build(self, monitor_tag: MonitorTag, _allocator: &ProtectedMemoryAllocator) -> DeadlineMonitor {
        let inner = Arc::new(DeadlineMonitorInner::new(monitor_tag, self.deadlines));
        DeadlineMonitor::new(inner)
    }

    // Used by FFI and config parsing code which prefer not to move builder instance

    pub(super) fn add_deadline_internal(&mut self, deadline_tag: DeadlineTagView<'_>, range: TimeRange) {
        self.deadlines.insert(DeadlineTag::new(deadline_tag), range);
    }
}

/// Deadline monitor.
pub struct DeadlineMonitor {
    inner: Arc<DeadlineMonitorInner>,
}

impl DeadlineMonitor {
    /// Create a new [`DeadlineMonitor`] instance.
    fn new(inner: Arc<DeadlineMonitorInner>) -> Self {
        Self { inner }
    }

    /// Acquires a deadline instance for the given tag.
    /// # Returns
    ///  - Ok(Deadline) - if the deadline was acquired successfully.
    ///  - Err(ErrorCode::AlreadyTaken) - if the deadline is already in use
    ///  - Err(ErrorCode::UnknownTag) - if the deadline tag is not registered
    pub fn get_deadline<'a>(&self, deadline_tag: impl Into<DeadlineTagView<'a>>) -> Result<Deadline, ErrorCode> {
        self.inner.get_deadline(deadline_tag.into())
    }

    /// Tag of this monitor, as given to the health monitor builder.
    pub fn tag(&self) -> MonitorTagView<'_> {
        self.inner.monitor_tag.view()
    }
}

impl Monitor for DeadlineMonitor {
    fn get_eval_handle(&self) -> MonitorEvalHandle {
        MonitorEvalHandle::new(Arc::clone(&self.inner))
    }
}

/// Represents a deadline that can be started and stopped.
pub struct Deadline {
    range: TimeRange,
    state_index: StateIndex,
    monitor: Arc<DeadlineMonitorInner>,
}

/// A handle representing a started deadline. When dropped, it stops the deadline.
pub struct DeadlineHandle<'a>(&'a mut Deadline);

impl DeadlineHandle<'_> {
    /// Stops the deadline. This is equivalent to dropping the handle.
    pub fn stop(self) {
        drop(self);
    }
}

impl Drop for DeadlineHandle<'_> {
    fn drop(&mut self) {
        self.0.stop_internal();
    }
}

impl Deadline {
    /// Tag of this deadline, kept by the monitor.
    fn tag(&self) -> &DeadlineTag {
        &self.monitor.active_deadlines[*self.state_index].0
    }

    ///
    /// Starts the deadline - it will be monitored by health monitoring system.
    ///
    /// # Returns
    ///  - Ok(DeadlineHandle) - if the deadline was started successfully.
    ///  - Err(ErrorCode::DeadlineFailed) - if the deadline was already missed before
    ///
    pub fn start(&mut self) -> Result<DeadlineHandle<'_>, ErrorCode> {
        // SAFETY:
        // `start_internal` changes the deadline state in one atomic update.
        // It returns `DeadlineFailed` when the deadline is running or was stopped too early.
        // The state then stays unchanged.
        unsafe { self.start_internal().map(|_| DeadlineHandle(self)) }
    }

    /// Starts the deadline - it will be monitored by health monitoring system.
    /// This function is for FFI usage only!
    ///
    /// # Safety
    ///
    /// Caller must ensure that deadline is not used until it's stopped.
    /// After this call You shall assure there's only a single owner of the `Deadline` instance and it does not call start before stopping.
    pub(super) unsafe fn start_internal(&mut self) -> Result<(), ErrorCode> {
        let now = duration_to_int::<u32>(self.monitor.monitor_starting_point.elapsed());
        let max_time = now + self.range.max().as_millis() as u32;

        let mut is_broken = false;
        let _ = self.monitor.active_deadlines[*self.state_index].1.update(|current| {
            if current.is_running() || current.is_underrun() {
                is_broken = true;
                return None; // Deadline is already missed, do nothing
            }

            let mut new = DeadlineStateSnapshot::default();
            new.set_timestamp_ms(max_time);
            new.set_running();
            Some(new)
        });

        if is_broken {
            warn!("Trying to start deadline {:?} that already failed", self.tag());
            Err(ErrorCode::DeadlineFailed)
        } else {
            Ok(())
        }
    }

    pub(super) fn stop_internal(&mut self) {
        let now = duration_to_int::<u32>(self.monitor.monitor_starting_point.elapsed());
        let max = self.range.max().as_millis() as u32;
        let min = self.range.min().as_millis() as u32;

        let mut possible_err = (None, 0);

        let _ = self.monitor.active_deadlines[*self.state_index]
            .1
            .update(|mut current| {
                debug_assert!(
                    current.is_running(),
                    "Deadline({:?}) is not running when trying to stop",
                    self.tag()
                );

                let expected = current.timestamp_ms();
                if expected < now {
                    possible_err = (Some(DeadlineEvaluationError::TooLate), now - expected);
                    return None; // Deadline missed, let state as is for BG thread to report
                }

                let start_time = expected - max;
                let earliest_time = start_time + min;

                if now < earliest_time {
                    // Finished too early, leave it for reporting by BG thread

                    current.set_underrun();
                    possible_err = (Some(DeadlineEvaluationError::TooEarly), earliest_time - now);
                    return Some(current);
                }

                Some(DeadlineStateSnapshot::default()) // Reset to stopped state as all fine
            });

        match possible_err {
            (Some(DeadlineEvaluationError::TooEarly), val) => {
                error!("Deadline {:?} stopped too early by {} ms", self.tag(), val);
            },
            (Some(DeadlineEvaluationError::TooLate), val) => {
                error!("Deadline {:?} stopped too late by {} ms", self.tag(), val);
            },
            (None, _) => {},
        }
    }

    // Here we add internal to start in case of FFI usage
}

impl core::fmt::Debug for Deadline {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        f.debug_struct("Deadline")
            .field("range", &self.range)
            .field("tag", self.tag())
            .field("state_index", &self.state_index)
            .finish()
    }
}

impl Drop for Deadline {
    fn drop(&mut self) {
        self.monitor.release_deadline(self.tag().view());
    }
}

struct DeadlineMonitorInner {
    /// Tag of this monitor.
    monitor_tag: MonitorTag,

    /// Monitor starting point.
    monitor_starting_point: Instant,

    // Templates for deadlines registered in the monitor to create `Deadline` instances.
    deadlines: HashMap<DeadlineTag, DeadlineTemplate>,

    // This is shared state. Each deadline template has assigned index into this array.
    // Each deadline instance updates its state (under given index) and the deadline pointing to a state is Single-Producer
    // On the other side there is background thread evaluating all deadlines states - this is Single-Consumer for each given state.
    active_deadlines: Arc<[(DeadlineTag, DeadlineState)]>,
}

impl MonitorEvaluator for DeadlineMonitorInner {
    fn evaluate(&self, _hmon_starting_point: Instant, on_error: &mut dyn FnMut(&MonitorTag, MonitorEvaluationError)) {
        for (deadline_tag, deadline) in self.active_deadlines.iter() {
            let snapshot = deadline.snapshot();
            if snapshot.is_underrun() {
                // Deadline finished too early, report
                warn!("Deadline ({:?}) finished too early!", deadline_tag);

                // Here we would normally report the underrun to the monitoring system
                on_error(&self.monitor_tag, DeadlineEvaluationError::TooEarly.into());
            } else if snapshot.is_running() {
                debug_assert!(
                    snapshot.is_stopped(),
                    "Deadline snapshot cannot be both running and stopped"
                );

                let now = duration_to_int::<u32>(self.monitor_starting_point.elapsed());
                let expected = snapshot.timestamp_ms();
                if now > expected {
                    // Deadline missed, report
                    warn!(
                        "Deadline ({:?}) missed! Expected: {}, now: {}",
                        deadline_tag, expected, now
                    );

                    // Here we would normally report the missed deadline to the monitoring system
                    on_error(&self.monitor_tag, DeadlineEvaluationError::TooLate.into());
                }
            }
        }
    }
}

impl DeadlineMonitorInner {
    fn new(monitor_tag: MonitorTag, deadlines: HashMap<DeadlineTag, TimeRange>) -> Self {
        let mut active_deadlines = vec![];

        let deadlines = deadlines
            .into_iter()
            .enumerate()
            .map(|(index, (deadline_tag, range))| {
                active_deadlines.push((DeadlineTag::new(&deadline_tag), DeadlineState::new()));
                (deadline_tag, DeadlineTemplate::new(range, StateIndex::new(index)))
            })
            .collect();

        Self {
            monitor_tag,
            deadlines,
            active_deadlines: active_deadlines.into(),
            monitor_starting_point: Instant::now(),
        }
    }

    fn release_deadline(&self, deadline_tag: DeadlineTagView<'_>) {
        if let Some(template) = self.deadlines.get(deadline_tag.as_str()) {
            template.release_deadline();
        } else {
            unreachable!("Releasing unknown deadline tag: {:?}", deadline_tag);
        }
    }

    pub(crate) fn get_deadline(self: &Arc<Self>, deadline_tag: DeadlineTagView<'_>) -> Result<Deadline, ErrorCode> {
        if let Some(template) = self.deadlines.get(deadline_tag.as_str()) {
            match template.acquire_deadline() {
                Some(range) => Ok(Deadline {
                    range,
                    monitor: self.clone(),
                    state_index: template.assigned_state_index,
                }),
                None => Err(ErrorCode::AlreadyTaken),
            }
        } else {
            Err(ErrorCode::UnknownTag)
        }
    }
}

#[score_testing_macros::test_mod_with_log]
#[cfg(all(test, not(loom)))]
mod tests {
    use super::*;
    use crate::error::ErrorCode;

    fn create_monitor_with_deadlines() -> DeadlineMonitor {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::new("deadline_monitor");
        DeadlineMonitorBuilder::new()
            .add_deadline(
                DeadlineTagView::new("deadline_long"),
                TimeRange::new(core::time::Duration::from_secs(1), core::time::Duration::from_secs(50)),
            )
            .add_deadline(
                DeadlineTagView::new("deadline_fast"),
                TimeRange::new(
                    core::time::Duration::from_millis(0),
                    core::time::Duration::from_millis(50),
                ),
            )
            .build(monitor_tag, &allocator)
    }

    fn create_monitor_with_multiple_running_deadlines() -> DeadlineMonitor {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::new("deadline_monitor");
        DeadlineMonitorBuilder::new()
            .add_deadline(
                DeadlineTagView::new("slow"),
                TimeRange::new(core::time::Duration::from_secs(0), core::time::Duration::from_secs(50)),
            )
            .add_deadline(
                DeadlineTagView::new("deadline_fast1"),
                TimeRange::new(
                    core::time::Duration::from_millis(0),
                    core::time::Duration::from_millis(50),
                ),
            )
            .add_deadline(
                DeadlineTagView::new("deadline_fast2"),
                TimeRange::new(
                    core::time::Duration::from_millis(0),
                    core::time::Duration::from_millis(34),
                ),
            )
            .add_deadline(
                DeadlineTagView::new("deadline_fast3"),
                TimeRange::new(
                    core::time::Duration::from_millis(0),
                    core::time::Duration::from_millis(10),
                ),
            )
            .build(monitor_tag, &allocator)
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__deadline_exclusive")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that getting a deadline with an unconfigured tag fails with UnknownTag.")]
    #[test]
    fn get_deadline_unknown_tag() {
        let monitor = create_monitor_with_deadlines();
        let result = monitor.get_deadline(DeadlineTagView::new("unknown"));
        assert_eq!(result.err(), Some(ErrorCode::UnknownTag));
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__deadline_exclusive")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that taking a deadline twice fails with AlreadyTaken.")]
    #[test]
    fn get_deadline_already_taken() {
        let monitor = create_monitor_with_deadlines();
        let _deadline = monitor.get_deadline(DeadlineTagView::new("deadline_long")).unwrap();
        let result = monitor.get_deadline(DeadlineTagView::new("deadline_long"));
        assert_eq!(result.err(), Some(ErrorCode::AlreadyTaken));
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__time_range_bounds")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a stop 1001 ms after the start of a deadline of 1 s to 50 s passes.")]
    #[test]
    fn start_stop_deadline_within_range_works() {
        let monitor = create_monitor_with_deadlines();
        let hmon_starting_point = Instant::now();
        let mut deadline = monitor.get_deadline(DeadlineTagView::new("deadline_long")).unwrap();
        let handle = deadline.start().unwrap();

        std::thread::sleep(core::time::Duration::from_millis(1001)); // Sleep to simulate work within the deadline range

        drop(handle); // stop the deadline

        monitor
            .inner
            .evaluate(hmon_starting_point, &mut |monitor_tag, deadline_failure| {
                panic!(
                    "Deadline {:?} should not have failed or underrun({:?})",
                    monitor_tag, deadline_failure
                );
            });
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__dl_too_early, comp_req__health_monitor__detect_latency")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that evaluation after an immediate stop of a deadline with a minimum of 1 s reports no error other than too early.")]
    #[test]
    fn start_stop_deadline_outside_ranges_is_error_when_dropped_before_evaluate() {
        let monitor = create_monitor_with_deadlines();
        let hmon_starting_point = Instant::now();
        let mut deadline = monitor.get_deadline(DeadlineTagView::new("deadline_long")).unwrap();
        let handle = deadline.start().unwrap();

        drop(handle); // stop the deadline

        monitor
            .inner
            .evaluate(hmon_starting_point, &mut |monitor_tag, deadline_failure| {
                assert_eq!(
                    deadline_failure,
                    DeadlineEvaluationError::TooEarly.into(),
                    "Deadline {:?} should not have failed({:?})",
                    monitor_tag,
                    deadline_failure
                );
            });
    }

    #[test]
    fn deadline_outside_time_range_is_error_when_dropped_after_evaluate() {
        let monitor = create_monitor_with_deadlines();
        let hmon_starting_point = Instant::now();
        let mut deadline = monitor.get_deadline(DeadlineTagView::new("deadline_long")).unwrap();
        let handle = deadline.start().unwrap();

        // So deadline stop happens after evaluate, still it should be reported as failed

        monitor
            .inner
            .evaluate(hmon_starting_point, &mut |monitor_tag, deadline_failure| {
                assert_eq!(
                    deadline_failure,
                    DeadlineEvaluationError::TooEarly.into(),
                    "Deadline {:?} should not have failed({:?})",
                    monitor_tag,
                    deadline_failure
                );
            });

        drop(handle); // stop the deadline
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__dl_failed_reuse, comp_req__health_monitor__failure_latch")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that a new start of a deadline stopped too early fails with DeadlineFailed and evaluation reports no error other than too early.")]
    #[test]
    fn deadline_failed_on_first_run_and_then_restarted_is_evaluated_as_error() {
        let monitor = create_monitor_with_deadlines();
        let hmon_starting_point = Instant::now();
        let mut deadline = monitor.get_deadline(DeadlineTagView::new("deadline_long")).unwrap();
        let handle = deadline.start().unwrap();

        // So deadline failed, then we start it again so it shall be already expired and also evaluation shall work
        drop(handle); // stop the deadline
        drop(deadline); // drop the deadline to release it
        let mut deadline = monitor.get_deadline(DeadlineTagView::new("deadline_long")).unwrap();
        let handle = deadline.start();
        assert_eq!(handle.err(), Some(ErrorCode::DeadlineFailed));

        monitor
            .inner
            .evaluate(hmon_starting_point, &mut |monitor_tag, deadline_failure| {
                assert_eq!(
                    deadline_failure,
                    DeadlineEvaluationError::TooEarly.into(),
                    "Deadline {:?} should not have failed ({:?})",
                    monitor_tag,
                    deadline_failure
                );
            });
    }

    #[test]
    fn start_stop_deadline_outside_ranges_is_evaluated_as_error() {
        let monitor = create_monitor_with_deadlines();
        let hmon_starting_point = Instant::now();
        let mut deadline = monitor.get_deadline(DeadlineTagView::new("deadline_fast")).unwrap();
        let handle = deadline.start().unwrap();

        drop(handle); // stop the deadline

        monitor
            .inner
            .evaluate(hmon_starting_point, &mut |monitor_tag, deadline_failure| {
                assert_eq!(
                    deadline_failure,
                    DeadlineEvaluationError::TooLate.into(),
                    "Deadline {:?} should not have failed({:?})",
                    monitor_tag,
                    deadline_failure
                );
            });
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__dl_no_stop")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that three started deadlines that all passed their maximum are each reported as too late.")]
    #[test]
    fn monitor_with_multiple_running_deadlines() {
        let monitor = create_monitor_with_multiple_running_deadlines();
        let hmon_starting_point = Instant::now();

        let mut deadline = monitor.get_deadline(DeadlineTagView::new("deadline_fast1")).unwrap();
        let _handle1 = deadline.start().unwrap();

        let mut deadline = monitor.get_deadline(DeadlineTagView::new("deadline_fast2")).unwrap();
        let _handle2 = deadline.start().unwrap();

        let mut deadline = monitor.get_deadline(DeadlineTagView::new("deadline_fast3")).unwrap();
        let _handle3 = deadline.start().unwrap();

        std::thread::sleep(core::time::Duration::from_millis(51)); // Sleep to simulate work within the deadline range

        let mut cnt = 0;

        monitor
            .inner
            .evaluate(hmon_starting_point, &mut |monitor_tag, deadline_failure| {
                cnt += 1;
                assert_eq!(
                    deadline_failure,
                    DeadlineEvaluationError::TooLate.into(),
                    "Deadline {:?} should not have failed({:?})",
                    monitor_tag,
                    deadline_failure
                );
            });

        assert_eq!(cnt, 3, "All three deadlines should have been evaluated");
    }
}
