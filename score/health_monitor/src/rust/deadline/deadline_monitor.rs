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
use crate::common::{
    abort_on_internal_error, duration_to_int, is_whole_millis, Instant, Monitor, MonitorEvalHandle, MonitorEvaluator,
    TimeRange,
};
use crate::deadline::common::{DeadlineTemplate, StateIndex};
use crate::deadline::deadline_state::{DeadlineState, DeadlineStateSnapshot, DEADLINE_TIMESTAMP_MAX_MS};
use crate::error::ErrorCode;
use crate::log::{error, warn, ScoreDebug};
use crate::protected_memory::ProtectedMemoryAllocator;
use crate::tag::{DeadlineTag, DeadlineTagView, MonitorTag, MonitorTagView};
use core::hash::Hash;
use core::time::Duration;
use std::collections::HashMap;
use std::sync::Arc;

/// Deadline evaluation errors.
#[derive(Debug, PartialEq, Eq, Clone, Copy, Hash, ScoreDebug)]
enum DeadlineEvaluationError {
    /// Finished too early.
    TooEarly,
    /// Finished too late.
    TooLate,
}

/// Builder for [`DeadlineMonitor`].
#[derive(Debug, Default)]
pub struct DeadlineMonitorBuilder {
    deadlines: Vec<(DeadlineTag, TimeRange)>,
}

impl DeadlineMonitorBuilder {
    /// Creates a new DeadlineMonitorBuilder
    pub fn new() -> Self {
        Self { deadlines: Vec::new() }
    }

    /// Adds a deadline with the given tag and duration range to the monitor.
    ///
    /// A second deadline with the same tag makes the health monitor build fail.
    /// A range that is not whole milliseconds, or a maximum above 2^41 - 1 milliseconds, does the same.
    pub fn add_deadline<'a>(mut self, deadline_tag: impl Into<DeadlineTagView<'a>>, range: TimeRange) -> Self {
        self.add_deadline_internal(deadline_tag.into(), range);
        self
    }

    /// Builds the DeadlineMonitor with the configured deadlines.
    ///
    /// Fails with [`ErrorCode::InvalidArgument`] if there is no deadline or a deadline tag repeats.
    /// It also fails if a range is not whole milliseconds or its maximum is above 2^41 - 1 milliseconds.
    pub(crate) fn build(
        self,
        monitor_tag: MonitorTag,
        _allocator: &ProtectedMemoryAllocator,
    ) -> Result<DeadlineMonitor, ErrorCode> {
        if self.deadlines.is_empty() {
            error!(
                "Deadline monitor {:?} No deadlines have been added. DeadlineMonitor cannot be created.",
                monitor_tag
            );
            return Err(ErrorCode::InvalidArgument);
        }

        // Each deadline is taken by its tag, so a repeated tag would leave a deadline that no one can take.
        for (index, (deadline_tag, _)) in self.deadlines.iter().enumerate() {
            if self.deadlines[..index].iter().any(|(tag, _)| tag == deadline_tag) {
                error!(
                    "Deadline monitor {:?} Deadline {:?} is defined more than once.",
                    monitor_tag, deadline_tag
                );
                return Err(ErrorCode::InvalidArgument);
            }
        }

        // The expected end of a deadline is its start plus the range maximum, and it has 41 bits.
        // This check keeps the range maximum alone in 41 bits, and `start` checks the sum.
        let largest_range = Duration::from_millis(DEADLINE_TIMESTAMP_MAX_MS);
        for (deadline_tag, range) in self.deadlines.iter() {
            // `as_millis()` at start and stop would truncate parts of a millisecond.
            if !is_whole_millis(range.min()) || !is_whole_millis(range.max()) {
                error!(
                    "Deadline monitor {:?} Deadline {:?} range {:?} to {:?} must be whole milliseconds.",
                    monitor_tag,
                    deadline_tag,
                    range.min(),
                    range.max()
                );
                return Err(ErrorCode::InvalidArgument);
            }
            if range.max() > largest_range {
                error!(
                    "Deadline monitor {:?} Deadline {:?} range maximum {:?} must be at most {:?}",
                    monitor_tag,
                    deadline_tag,
                    range.max(),
                    largest_range
                );
                return Err(ErrorCode::InvalidArgument);
            }
        }

        let inner = Arc::new(DeadlineMonitorInner::new(monitor_tag, self.deadlines));
        Ok(DeadlineMonitor::new(inner))
    }

    // Used by FFI and config parsing code which prefer not to move builder instance

    pub(super) fn add_deadline_internal(&mut self, deadline_tag: DeadlineTagView<'_>, range: TimeRange) {
        self.deadlines.push((DeadlineTag::new(deadline_tag), range));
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
        // `DeadlineHandle` borrows the deadline mutably until its `Drop` calls `stop_internal`.
        // Safe code cannot call `start` again before the deadline stops.
        // If the handle leaks, `start_internal` sees the running state and returns `DeadlineFailed`.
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
        // The expected end has 41 bits, so a later end is a time calculation overflow and the process fails silent.
        let end = self.monitor.monitor_starting_point.elapsed() + self.range.max();
        let max_time = match u64::try_from(end.as_millis()) {
            Ok(max_time) if max_time <= DEADLINE_TIMESTAMP_MAX_MS => max_time,
            _ => abort_on_internal_error("Deadline expected end does not fit 41 bits"),
        };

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
        let now = duration_to_int::<u64>(self.monitor.monitor_starting_point.elapsed());
        let max = duration_to_int::<u64>(self.range.max());
        let min = duration_to_int::<u64>(self.range.min());

        let mut possible_err = (None, 0u64);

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
    fn evaluate(&self, _hmon_starting_point: Instant) -> bool {
        let mut healthy = true;
        // Reading the clock before any state keeps a stop in time between the two reads from being reported as missed.
        let now = duration_to_int::<u64>(self.monitor_starting_point.elapsed());
        for (deadline_tag, deadline) in self.active_deadlines.iter() {
            let snapshot = deadline.snapshot();
            if snapshot.is_underrun() {
                // Deadline finished too early, report
                warn!(
                    "Deadline monitor {:?} Deadline {:?} finished too early!",
                    self.monitor_tag, deadline_tag
                );
                healthy = false;
            } else if snapshot.is_running() {
                debug_assert!(
                    snapshot.is_stopped(),
                    "Deadline snapshot cannot be both running and stopped"
                );

                let expected = snapshot.timestamp_ms();
                if now > expected {
                    // Deadline missed, report
                    warn!(
                        "Deadline monitor {:?} Deadline {:?} missed! Expected: {}, now: {}",
                        self.monitor_tag, deadline_tag, expected, now
                    );
                    healthy = false;
                }
            }
        }
        healthy
    }
}

impl DeadlineMonitorInner {
    fn new(monitor_tag: MonitorTag, deadlines: Vec<(DeadlineTag, TimeRange)>) -> Self {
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
            abort_on_internal_error("Released deadline is not in the deadline monitor");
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
    use crate::death_test::assert_aborts;
    use crate::error::ErrorCode;
    use crate::mock_time::MockClock;
    use core::time::Duration;

    fn create_monitor_with_deadlines() -> DeadlineMonitor {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::new("deadline_monitor");
        DeadlineMonitorBuilder::new()
            .add_deadline(
                DeadlineTagView::new("deadline_long"),
                TimeRange::from_range(core::time::Duration::from_secs(1), core::time::Duration::from_secs(50)).unwrap(),
            )
            .add_deadline(
                DeadlineTagView::new("deadline_fast"),
                TimeRange::from_range(
                    core::time::Duration::from_millis(0),
                    core::time::Duration::from_millis(50),
                )
                .unwrap(),
            )
            .build(monitor_tag, &allocator)
            .unwrap()
    }

    fn create_monitor_with_multiple_running_deadlines() -> DeadlineMonitor {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::new("deadline_monitor");
        DeadlineMonitorBuilder::new()
            .add_deadline(
                DeadlineTagView::new("slow"),
                TimeRange::from_range(core::time::Duration::from_secs(0), core::time::Duration::from_secs(50)).unwrap(),
            )
            .add_deadline(
                DeadlineTagView::new("deadline_fast1"),
                TimeRange::from_range(
                    core::time::Duration::from_millis(0),
                    core::time::Duration::from_millis(50),
                )
                .unwrap(),
            )
            .add_deadline(
                DeadlineTagView::new("deadline_fast2"),
                TimeRange::from_range(
                    core::time::Duration::from_millis(0),
                    core::time::Duration::from_millis(34),
                )
                .unwrap(),
            )
            .add_deadline(
                DeadlineTagView::new("deadline_fast3"),
                TimeRange::from_range(
                    core::time::Duration::from_millis(0),
                    core::time::Duration::from_millis(10),
                )
                .unwrap(),
            )
            .build(monitor_tag, &allocator)
            .unwrap()
    }

    fn build_with_deadlines(deadlines: &[(&str, TimeRange)]) -> Result<DeadlineMonitor, ErrorCode> {
        let allocator = ProtectedMemoryAllocator {};
        let mut builder = DeadlineMonitorBuilder::new();
        for (tag, range) in deadlines {
            builder = builder.add_deadline(*tag, *range);
        }
        builder.build(MonitorTag::new("deadline_monitor"), &allocator)
    }

    fn range_ms(min: u64, max: u64) -> TimeRange {
        TimeRange::from_range(Duration::from_millis(min), Duration::from_millis(max)).unwrap()
    }

    /// Largest range maximum in milliseconds, as the expected end of a deadline has 41 bits.
    const LARGEST_41_BIT_MS: u64 = (1 << 41) - 1;

    #[test]
    fn deadline_build_without_deadlines() {
        assert!(build_with_deadlines(&[]).is_err_and(|e| e == ErrorCode::InvalidArgument));
    }

    #[test]
    fn deadline_build_repeated_tag() {
        let different_ranges = [("a", range_ms(1, 2)), ("b", range_ms(1, 2)), ("a", range_ms(5, 9))];
        assert!(build_with_deadlines(&different_ranges).is_err_and(|e| e == ErrorCode::InvalidArgument));
        let equal_ranges = [("a", range_ms(1, 2)), ("a", range_ms(1, 2))];
        assert!(build_with_deadlines(&equal_ranges).is_err_and(|e| e == ErrorCode::InvalidArgument));
    }

    #[test]
    fn deadline_build_range_max_of_41_bits() {
        assert!(build_with_deadlines(&[("a", range_ms(0, LARGEST_41_BIT_MS))]).is_ok());
    }

    #[test]
    #[cfg_attr(miri, ignore)] // Miri cannot start a process.
    fn deadline_start_end_above_41_bits() {
        assert_aborts(
            "deadline::deadline_monitor::tests::deadline_start_end_above_41_bits",
            || {
                let monitor = build_with_deadlines(&[("a", range_ms(0, LARGEST_41_BIT_MS))]).unwrap();
                let mut deadline = monitor.get_deadline("a").unwrap();
                // The monitor clock must pass 0 ms, so start plus the range maximum passes 41 bits.
                MockClock::advance(Duration::from_millis(2));
                let _handle = deadline.start();
            },
        );
    }

    #[test]
    #[cfg_attr(miri, ignore)] // Miri cannot start a process.
    fn deadline_start_end_above_64_bits() {
        assert_aborts(
            "deadline::deadline_monitor::tests::deadline_start_end_above_64_bits",
            || {
                let monitor = build_with_deadlines(&[("a", range_ms(80, 120))]).unwrap();
                let mut deadline = monitor.get_deadline("a").unwrap();
                MockClock::advance(Duration::from_secs(u64::MAX / 1000 + 1));
                let _handle = deadline.start();
            },
        );
    }

    #[test]
    fn deadline_build_range_max_above_41_bits() {
        let first = [("a", range_ms(0, LARGEST_41_BIT_MS + 1))];
        assert!(build_with_deadlines(&first).is_err_and(|e| e == ErrorCode::InvalidArgument));
        let later = [("a", range_ms(80, 120)), ("b", range_ms(0, LARGEST_41_BIT_MS + 1))];
        assert!(build_with_deadlines(&later).is_err_and(|e| e == ErrorCode::InvalidArgument));
    }

    #[test]
    fn deadline_build_sub_millisecond_range() {
        let min_with_fraction = TimeRange::from_range(Duration::from_micros(500), Duration::from_millis(2)).unwrap();
        assert!(build_with_deadlines(&[("a", min_with_fraction)]).is_err_and(|e| e == ErrorCode::InvalidArgument));
        let max_with_fraction = TimeRange::from_range(Duration::from_millis(1), Duration::from_micros(1_500)).unwrap();
        assert!(build_with_deadlines(&[("a", max_with_fraction)]).is_err_and(|e| e == ErrorCode::InvalidArgument));
    }

    #[test]
    fn deadline_monitor_evaluates_deadlines_in_insertion_order() {
        let tags = ["dl_e", "dl_b", "dl_d", "dl_a", "dl_c"];
        let deadlines = tags.map(|tag| (tag, range_ms(100, 200)));
        let monitor = build_with_deadlines(&deadlines).unwrap();

        let active_tags: Vec<&str> = monitor
            .inner
            .active_deadlines
            .iter()
            .map(|(tag, _)| tag.as_str())
            .collect();
        assert_eq!(active_tags, tags);
    }

    #[test]
    fn get_deadline_unknown_tag() {
        let monitor = create_monitor_with_deadlines();
        let result = monitor.get_deadline(DeadlineTagView::new("unknown"));
        assert_eq!(result.err(), Some(ErrorCode::UnknownTag));
    }

    #[test]
    fn get_deadline_already_taken() {
        let monitor = create_monitor_with_deadlines();
        let _deadline = monitor.get_deadline(DeadlineTagView::new("deadline_long")).unwrap();
        let result = monitor.get_deadline(DeadlineTagView::new("deadline_long"));
        assert_eq!(result.err(), Some(ErrorCode::AlreadyTaken));
    }

    #[test]
    fn get_deadline_twice_fails_until_released() {
        let monitor = create_monitor_with_deadlines();
        let deadline = monitor.get_deadline(DeadlineTagView::new("deadline_long")).unwrap();
        let result = monitor.get_deadline(DeadlineTagView::new("deadline_long"));
        assert_eq!(result.err(), Some(ErrorCode::AlreadyTaken));

        drop(deadline);
        assert!(monitor.get_deadline(DeadlineTagView::new("deadline_long")).is_ok());
    }

    #[test]
    fn start_stop_deadline_within_range_works() {
        let monitor = create_monitor_with_deadlines();
        let hmon_starting_point = Instant::now();
        let mut deadline = monitor.get_deadline(DeadlineTagView::new("deadline_long")).unwrap();
        let handle = deadline.start().unwrap();

        MockClock::advance(core::time::Duration::from_millis(1001)); // Simulate work within the deadline range

        drop(handle); // stop the deadline

        assert!(monitor.inner.evaluate(hmon_starting_point));
    }

    #[test]
    fn start_stop_deadline_outside_ranges_is_error_when_dropped_before_evaluate() {
        let monitor = create_monitor_with_deadlines();
        let hmon_starting_point = Instant::now();
        let mut deadline = monitor.get_deadline(DeadlineTagView::new("deadline_long")).unwrap();
        let handle = deadline.start().unwrap();

        drop(handle); // stop the deadline

        assert!(!monitor.inner.evaluate(hmon_starting_point));
    }

    #[test]
    fn early_stop_after_an_evaluation_inside_the_range_fails() {
        let monitor = create_monitor_with_deadlines();
        let hmon_starting_point = Instant::now();
        let mut deadline = monitor.get_deadline(DeadlineTagView::new("deadline_long")).unwrap();
        let handle = deadline.start().unwrap();

        // The running deadline is inside its range, so this evaluation passes.
        assert!(monitor.inner.evaluate(hmon_starting_point));

        drop(handle); // stop the deadline too early

        // The next evaluation reports the early stop.
        assert!(!monitor.inner.evaluate(hmon_starting_point));
    }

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

        assert!(!monitor.inner.evaluate(hmon_starting_point));
    }

    #[test]
    fn stop_at_the_start_passes_for_a_zero_minimum() {
        let monitor = create_monitor_with_deadlines();
        let hmon_starting_point = Instant::now();
        let mut deadline = monitor.get_deadline(DeadlineTagView::new("deadline_fast")).unwrap();
        let handle = deadline.start().unwrap();

        drop(handle); // stop the deadline, inside its range of 0 to 50 ms

        assert!(monitor.inner.evaluate(hmon_starting_point));
    }

    #[test]
    fn start_stop_deadline_outside_ranges_is_evaluated_as_error() {
        let monitor = create_monitor_with_deadlines();
        let hmon_starting_point = Instant::now();
        let mut deadline = monitor.get_deadline(DeadlineTagView::new("deadline_fast")).unwrap();
        let handle = deadline.start().unwrap();

        MockClock::advance(core::time::Duration::from_millis(51)); // Simulate work after the deadline range

        drop(handle); // stop the deadline

        assert!(!monitor.inner.evaluate(hmon_starting_point));
    }

    /// Starts a deadline with the range `range`, stops it after `stop_ms` and evaluates the monitor.
    /// Returns `false` if the monitor failed.
    fn stop_range_eval_test(range: TimeRange, stop_ms: u64) -> bool {
        let monitor = build_with_deadlines(&[("a", range)]).unwrap();
        let mut deadline = monitor.get_deadline("a").unwrap();
        MockClock::advance(Duration::from_millis(10));
        let handle = deadline.start().unwrap();

        MockClock::advance(Duration::from_millis(stop_ms));
        drop(handle); // stop the deadline

        let passed = monitor.get_eval_handle().evaluate(Instant::now());
        // Only a deadline that did not fail starts again.
        assert_eq!(deadline.start().is_ok(), passed);
        passed
    }

    /// Does the same as `stop_range_eval_test` for a range of 80 ms to 120 ms.
    fn stop_eval_test(stop_ms: u64) -> bool {
        stop_range_eval_test(range_ms(80, 120), stop_ms)
    }

    /// Minimum of a range above 32 bits, in milliseconds.
    /// The upper bits of the bounds differ, so a truncation of both bounds changes the earliest stop.
    const WIDE_MIN_MS: u64 = (1 << 32) + 80;
    /// Maximum of the same range, in milliseconds.
    const WIDE_MAX_MS: u64 = (1 << 33) + 120;

    #[test]
    fn stop_at_exactly_the_minimum_passes() {
        assert!(stop_eval_test(80));
    }

    #[test]
    fn stop_at_exactly_the_maximum_passes() {
        assert!(stop_eval_test(120));
    }

    #[test]
    fn stop_one_millisecond_before_the_minimum_fails() {
        assert!(!stop_eval_test(79));
    }

    #[test]
    fn stop_one_millisecond_after_the_maximum_fails() {
        assert!(!stop_eval_test(121));
    }

    #[test]
    fn stop_at_exactly_the_minimum_of_a_range_above_32_bits_passes() {
        assert!(stop_range_eval_test(range_ms(WIDE_MIN_MS, WIDE_MAX_MS), WIDE_MIN_MS));
    }

    #[test]
    fn stop_one_millisecond_before_the_minimum_of_a_range_above_32_bits_fails() {
        assert!(!stop_range_eval_test(
            range_ms(WIDE_MIN_MS, WIDE_MAX_MS),
            WIDE_MIN_MS - 1
        ));
    }

    /// Starts a deadline with a range of 80 ms to 120 ms and evaluates the monitor after `running_ms`.
    /// Returns `false` if the monitor failed.
    fn running_eval_test(running_ms: u64) -> bool {
        let monitor = build_with_deadlines(&[("a", range_ms(80, 120))]).unwrap();
        let mut deadline = monitor.get_deadline("a").unwrap();
        MockClock::advance(Duration::from_millis(10));
        let _handle = deadline.start().unwrap();

        MockClock::advance(Duration::from_millis(running_ms));

        monitor.get_eval_handle().evaluate(Instant::now())
    }

    #[test]
    fn running_deadline_at_exactly_the_maximum_passes() {
        assert!(running_eval_test(120));
    }

    #[test]
    fn running_deadline_one_millisecond_past_the_maximum_fails() {
        assert!(!running_eval_test(121));
    }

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

        MockClock::advance(core::time::Duration::from_millis(51)); // Simulate work past the maximum of all three deadlines

        assert!(!monitor.inner.evaluate(hmon_starting_point));
    }

    #[test]
    fn evaluate_past_41_bits_passes_for_a_deadline_that_never_started() {
        let monitor = build_with_deadlines(&[("a", range_ms(80, 120))]).unwrap();
        MockClock::advance(Duration::from_millis(LARGEST_41_BIT_MS + 1));
        let _deadline = monitor.get_deadline("a").unwrap();

        assert!(monitor.inner.evaluate(Instant::now()));
    }

    #[test]
    fn running_deadline_past_41_bits_fails() {
        let monitor = build_with_deadlines(&[("a", range_ms(80, 120))]).unwrap();
        MockClock::advance(Duration::from_millis(LARGEST_41_BIT_MS - 170));
        let mut deadline = monitor.get_deadline("a").unwrap();
        // The expected end is about 2^41 - 50 ms, so it fits 41 bits.
        let _handle = deadline.start().unwrap();

        MockClock::advance(Duration::from_millis(200));

        assert!(!monitor.inner.evaluate(Instant::now()));
    }

    #[test]
    fn stop_past_41_bits_fails() {
        let monitor = build_with_deadlines(&[("a", range_ms(80, 120))]).unwrap();
        MockClock::advance(Duration::from_millis(LARGEST_41_BIT_MS - 170));
        let mut deadline = monitor.get_deadline("a").unwrap();
        // The expected end is about 2^41 - 50 ms, so it fits 41 bits.
        let handle = deadline.start().unwrap();

        MockClock::advance(Duration::from_millis(200));
        drop(handle); // stop the deadline too late

        assert!(!monitor.inner.evaluate(Instant::now()));
    }
}

#[cfg(all(test, loom))]
mod loom_tests {
    use super::*;
    use crate::mock_time::MockClock;
    use loom::thread::spawn;

    // The spawned thread evaluates and the main thread reports, because loom compares a write only with the last access.
    // A report loads the state before it writes.
    // On the spawned thread, that load would hide the earlier load of the evaluation, and loom would run one order only.

    fn create_monitor(min_ms: u64, max_ms: u64) -> DeadlineMonitor {
        let range = TimeRange::from_range(Duration::from_millis(min_ms), Duration::from_millis(max_ms)).unwrap();
        DeadlineMonitorBuilder::new()
            .add_deadline("deadline", range)
            .build(MonitorTag::new("deadline_monitor"), &ProtectedMemoryAllocator {})
            .unwrap()
    }

    #[test]
    fn deadline_monitor_start_stop_evaluate_in_range() {
        loom::model(|| {
            let monitor = create_monitor(0, 70);
            let mut deadline = monitor.get_deadline("deadline").unwrap();
            let hmon_starting_point = Instant::now();
            // At 0 ms, a running state without its timestamp would pass the evaluation.
            MockClock::advance(Duration::from_millis(10));

            let eval_handle = monitor.get_eval_handle();
            let evaluation = spawn(move || eval_handle.evaluate(hmon_starting_point));

            drop(deadline.start().unwrap());

            assert!(evaluation.join().unwrap());
            assert!(monitor.get_eval_handle().evaluate(hmon_starting_point));
        });
    }

    #[test]
    fn deadline_monitor_start_stop_evaluate_too_early() {
        loom::model(|| {
            let monitor = create_monitor(30, 70);
            let mut deadline = monitor.get_deadline("deadline").unwrap();
            let hmon_starting_point = Instant::now();

            let eval_handle = monitor.get_eval_handle();
            let evaluation = spawn(move || eval_handle.evaluate(hmon_starting_point));

            drop(deadline.start().unwrap());

            // The early stop can come after this evaluation.
            let _ = evaluation.join().unwrap();
            assert!(!monitor.get_eval_handle().evaluate(hmon_starting_point));
        });
    }

    #[test]
    fn deadline_monitor_start_stop_evaluate_too_late() {
        loom::model(|| {
            let monitor = create_monitor(30, 70);
            let mut deadline = monitor.get_deadline("deadline").unwrap();
            let hmon_starting_point = Instant::now();

            let eval_handle = monitor.get_eval_handle();
            let evaluation = spawn(move || eval_handle.evaluate(hmon_starting_point));

            let handle = deadline.start().unwrap();
            MockClock::advance(Duration::from_millis(100));
            drop(handle); // stop the deadline too late

            // The late stop can come after this evaluation.
            let _ = evaluation.join().unwrap();
            assert!(!monitor.get_eval_handle().evaluate(hmon_starting_point));
        });
    }
}
