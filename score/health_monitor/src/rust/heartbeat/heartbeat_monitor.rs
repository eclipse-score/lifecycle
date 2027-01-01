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
    duration_to_int, is_whole_millis, time_offset, Instant, Monitor, MonitorEvalHandle, MonitorEvaluator, TimeRange,
};
use crate::error::ErrorCode;
use crate::heartbeat::heartbeat_state::HeartbeatState;
use crate::log::{error, warn};
use crate::protected_memory::ProtectedMemoryAllocator;
use crate::tag::{MonitorTag, MonitorTagView};
use core::sync::atomic::{AtomicU64, Ordering};
use core::time::Duration;
use score_log::ScoreDebug;
use std::sync::Arc;

/// Builder for [`HeartbeatMonitor`].
#[derive(Debug)]
pub struct HeartbeatMonitorBuilder {
    /// Time range between heartbeats.
    range: TimeRange,
}

impl HeartbeatMonitorBuilder {
    /// Create a new [`HeartbeatMonitorBuilder`].
    ///
    /// - `range` - time range between heartbeats, in whole milliseconds and at most `u64::MAX` milliseconds.
    pub fn new(range: TimeRange) -> Self {
        Self { range }
    }

    /// Build the [`HeartbeatMonitor`].
    ///
    /// - `monitor_tag` - tag of this monitor.
    /// - `internal_processing_cycle` - health monitor processing cycle.
    /// - `_allocator` - protected memory allocator.
    pub(crate) fn build(
        self,
        monitor_tag: MonitorTag,
        internal_processing_cycle: Duration,
        _allocator: &ProtectedMemoryAllocator,
    ) -> Result<HeartbeatMonitor, ErrorCode> {
        // `as_millis()` would truncate parts of a millisecond.
        if !is_whole_millis(self.range.min()) || !is_whole_millis(self.range.max()) {
            error!(
                "Heartbeat monitor {:?} range {:?} to {:?} must be whole milliseconds.",
                monitor_tag,
                self.range.min(),
                self.range.max()
            );
            return Err(ErrorCode::InvalidArgument);
        }
        // The monitor holds the range in `u64` milliseconds.
        let largest_range = Duration::from_millis(u64::MAX);
        if self.range.max() > largest_range {
            error!(
                "Heartbeat monitor {:?} range maximum {:?} must be at most {:?}",
                monitor_tag,
                self.range.max(),
                largest_range
            );
            return Err(ErrorCode::InvalidArgument);
        }
        // Same as 2 * min <= cycle, without a multiplication that overflows for a large minimum.
        if self.range.min() <= internal_processing_cycle / 2 {
            error!(
                "Heartbeat monitor {:?} Internal processing cycle duration {:?} must be shorter than two shortest allowed ranges {:?}",
                monitor_tag,
                internal_processing_cycle,
                self.range.min()
            );
            return Err(ErrorCode::InvalidArgument);
        }

        let inner = Arc::new(HeartbeatMonitorInner::new(monitor_tag, self.range));
        Ok(HeartbeatMonitor::new(inner))
    }
}

/// Heartbeat monitor.
pub struct HeartbeatMonitor {
    inner: Arc<HeartbeatMonitorInner>,
}

impl HeartbeatMonitor {
    /// Create a new [`HeartbeatMonitor`] instance.
    fn new(inner: Arc<HeartbeatMonitorInner>) -> Self {
        Self { inner }
    }

    /// Provide a heartbeat.
    pub fn heartbeat(&self) {
        self.inner.heartbeat()
    }

    /// Tag of this monitor, as given to the health monitor builder.
    pub fn tag(&self) -> MonitorTagView<'_> {
        self.inner.monitor_tag.view()
    }
}

impl Monitor for HeartbeatMonitor {
    fn get_eval_handle(&self) -> MonitorEvalHandle {
        MonitorEvalHandle::new(Arc::clone(&self.inner))
    }
}

impl MonitorEvaluator for HeartbeatMonitorInner {
    fn evaluate(&self, hmon_starting_point: Instant) -> bool {
        // Get cycle start timestamp.
        let start_timestamp = self.start_timestamp.load(Ordering::Acquire);

        // Get the HMON start and the current time, both in ms since monitor creation.
        let offset = time_offset(hmon_starting_point, self.monitor_starting_point)
            .expect("HMON starting point is earlier than monitor starting point");
        let monitor_now = duration_to_int::<u64>(self.monitor_starting_point.elapsed());

        // Load and reset current monitor state.
        let snapshot = self.heartbeat_state.reset();

        // Get and recalculate snapshot timestamps.
        // IMPORTANT: first heartbeat is obtained when HMON time is unknown.
        // It is necessary to:
        // - use offset as cycle starting point.
        // - get heartbeat snapshot in relation to zero point.
        let start_timestamp = if start_timestamp > 0 { start_timestamp } else { offset };
        let heartbeat_timestamp = snapshot.heartbeat_timestamp();

        // Get allowed time range as absolute values.
        let range = self.range.offset(start_timestamp);

        // Check current counter state.
        let counter = snapshot.counter();
        // Disallow multiple heartbeats in same heartbeat cycle.
        if counter > 1 {
            warn!("Heartbeat monitor {:?} Multiple heartbeats detected", self.monitor_tag);
            return false;
        }
        // Handle no heartbeats.
        else if counter == 0 {
            // No heartbeats after time range is an error.
            // Otherwise it's accepted, but function should not continue.
            if monitor_now > range.max {
                let offset = monitor_now - range.max;
                warn!(
                    "Heartbeat monitor {:?} No heartbeat detected, observed after range: {}",
                    self.monitor_tag, offset
                );
                return false;
            }
            // Either way - execution is stopped here.
            return true;
        }

        // Check current heartbeat state.
        // Heartbeat before allowed range.
        if heartbeat_timestamp < range.min {
            let offset = range.min - heartbeat_timestamp;
            warn!(
                "Heartbeat monitor {:?} Heartbeat occurred too early, offset to range: {}",
                self.monitor_tag, offset
            );
            return false;
        }
        // Heartbeat after allowed range.
        if heartbeat_timestamp > range.max {
            let offset = heartbeat_timestamp - range.max;
            warn!(
                "Heartbeat monitor {:?} Heartbeat occurred too late, offset to range: {}",
                self.monitor_tag, offset
            );
            return false;
        }

        // Heartbeat in allowed state.
        // Update heartbeat monitor state with a current heartbeat as a beginning of a new cycle.
        self.start_timestamp.store(heartbeat_timestamp, Ordering::Release);
        true
    }
}

/// Time range using [`u64`].
#[derive(ScoreDebug)]
struct InternalRange {
    min: u64,
    max: u64,
}

impl InternalRange {
    /// Create range using provided values.
    fn new(min: u64, max: u64) -> Self {
        assert!(min <= max, "provided min is greater than provided max");
        Self { min, max }
    }

    /// Create range with values offset by timestamp.
    /// A bound beyond `u64::MAX` milliseconds saturates, because the monitor time never reaches it.
    fn offset(&self, timestamp: u64) -> Self {
        Self::new(self.min.saturating_add(timestamp), self.max.saturating_add(timestamp))
    }
}

impl From<TimeRange> for InternalRange {
    fn from(value: TimeRange) -> Self {
        let min = duration_to_int(value.min());
        let max = duration_to_int(value.max());
        Self::new(min, max)
    }
}

pub(crate) struct HeartbeatMonitorInner {
    /// Tag of this monitor.
    monitor_tag: MonitorTag,

    /// Time range between heartbeats.
    range: InternalRange,

    /// Monitor starting point.
    monitor_starting_point: Instant,

    /// Current heartbeat state.
    /// Contains data in relation to [`Self::monitor_starting_point`].
    heartbeat_state: HeartbeatState,

    /// Current cycle start timestamp.
    ///
    /// `AtomicU64` is used to allow mutability inside `Arc`.
    /// Variable is only accessed by worker thread.
    start_timestamp: AtomicU64,
}

impl HeartbeatMonitorInner {
    fn new(monitor_tag: MonitorTag, range: TimeRange) -> Self {
        let monitor_starting_point = Instant::now();
        let heartbeat_state = HeartbeatState::new();
        Self {
            monitor_tag,
            range: InternalRange::from(range),
            monitor_starting_point,
            heartbeat_state,
            start_timestamp: AtomicU64::new(0),
        }
    }

    /// Provide a heartbeat.
    fn heartbeat(&self) {
        // Get current timestamp.
        let monitor_now = duration_to_int(self.monitor_starting_point.elapsed());

        // Set heartbeat timestamp and update counter.
        let _ = self.heartbeat_state.update(|mut current_state| {
            current_state.set_heartbeat_timestamp(monitor_now);
            current_state.increment_counter();
            Some(current_state)
        });
    }
}

#[cfg(test)]
mod test_common {
    use crate::common::{Instant, TimeRange};
    use crate::mock_time::MockClock;
    use core::time::Duration;

    pub(super) const TAG: &str = "heartbeat_monitor";

    pub(super) fn advance_to(target: Duration, start: Instant) {
        MockClock::advance(target.saturating_sub(start.elapsed()));
    }

    pub(super) fn range_from_ms(min: u64, max: u64) -> TimeRange {
        TimeRange::from_range(Duration::from_millis(min), Duration::from_millis(max)).unwrap()
    }
}

#[score_testing_macros::test_mod_with_log]
#[cfg(all(test, not(loom)))]
mod tests {
    use crate::common::{Instant, Monitor, MonitorEvaluator, TimeRange};
    use crate::error::ErrorCode;
    use crate::heartbeat::heartbeat_monitor::test_common::{advance_to, range_from_ms, TAG};
    use crate::heartbeat::{HeartbeatMonitor, HeartbeatMonitorBuilder};
    use crate::mock_time::MockClock;
    use crate::protected_memory::ProtectedMemoryAllocator;
    use crate::tag::MonitorTag;
    use core::time::Duration;

    #[test]
    fn heartbeat_monitor_builder_build_ok() {
        let range = TimeRange::from_range(Duration::from_millis(500), Duration::from_millis(1000)).unwrap();
        let monitor_tag = MonitorTag::new("heartbeat_monitor");
        let internal_processing_cycle = Duration::from_millis(100);
        let allocator = ProtectedMemoryAllocator {};
        let result = HeartbeatMonitorBuilder::new(range).build(monitor_tag, internal_processing_cycle, &allocator);
        assert!(result.is_ok());
    }

    #[test]
    fn heartbeat_monitor_builder_build_invalid_internal_processing_cycle() {
        let range = TimeRange::from_range(Duration::from_millis(500), Duration::from_millis(1000)).unwrap();
        let monitor_tag = MonitorTag::new("heartbeat_monitor");
        let internal_processing_cycle = Duration::from_millis(1000);
        let allocator = ProtectedMemoryAllocator {};
        let result = HeartbeatMonitorBuilder::new(range).build(monitor_tag, internal_processing_cycle, &allocator);
        assert!(result.is_err_and(|e| e == ErrorCode::InvalidArgument));
    }

    fn build_with_cycle(range: TimeRange, internal_processing_cycle: Duration) -> Result<HeartbeatMonitor, ErrorCode> {
        let allocator = ProtectedMemoryAllocator {};
        HeartbeatMonitorBuilder::new(range).build(MonitorTag::new(TAG), internal_processing_cycle, &allocator)
    }

    #[test]
    fn heartbeat_builder_accepts_cycle_shorter_than_twice_range_min() {
        assert!(build_with_cycle(range_from_ms(500, 1000), Duration::from_millis(999)).is_ok());
    }

    #[test]
    fn heartbeat_builder_rejects_cycle_longer_than_twice_range_min() {
        let result = build_with_cycle(range_from_ms(500, 1000), Duration::from_millis(1001));
        assert!(result.is_err_and(|e| e == ErrorCode::InvalidArgument));
    }

    #[test]
    fn heartbeat_builder_accepts_largest_range_min_without_overflow() {
        let largest = u64::MAX;
        let monitor = build_with_cycle(range_from_ms(largest - 1, largest), Duration::from_millis(1)).unwrap();

        // The evaluation adds the time since the monitor start to the range.
        MockClock::advance(Duration::from_millis(2));
        assert!(monitor.get_eval_handle().evaluate(Instant::now()));
    }

    #[test]
    fn heartbeat_builder_rejects_range_max_beyond_the_largest_milliseconds() {
        let largest = Duration::from_millis(u64::MAX);
        let cycle = Duration::from_millis(1);
        for range in [
            TimeRange::from_range(largest, largest + Duration::from_millis(1)).unwrap(),
            TimeRange::from_range(Duration::from_secs(u64::MAX), Duration::from_secs(u64::MAX)).unwrap(),
        ] {
            assert!(build_with_cycle(range, cycle).is_err_and(|e| e == ErrorCode::InvalidArgument));
        }
    }

    #[test]
    fn heartbeat_builder_rejects_sub_millisecond_range() {
        let cycle = Duration::from_millis(100);
        let min_with_fraction =
            TimeRange::from_range(Duration::from_micros(500_500), Duration::from_millis(1000)).unwrap();
        assert!(build_with_cycle(min_with_fraction, cycle).is_err_and(|e| e == ErrorCode::InvalidArgument));
        let max_with_fraction =
            TimeRange::from_range(Duration::from_millis(500), Duration::from_micros(1_000_500)).unwrap();
        assert!(build_with_cycle(max_with_fraction, cycle).is_err_and(|e| e == ErrorCode::InvalidArgument));
    }

    fn create_monitor_single_cycle(range: TimeRange) -> HeartbeatMonitor {
        let monitor_tag = MonitorTag::new(TAG);
        let internal_processing_cycle = Duration::from_millis(1);
        let allocator = ProtectedMemoryAllocator {};
        HeartbeatMonitorBuilder::new(range)
            .build(monitor_tag, internal_processing_cycle, &allocator)
            .unwrap()
    }

    #[test]
    fn heartbeat_monitor_no_beat_evaluate_early() {
        let range = range_from_ms(80, 120);
        let monitor = create_monitor_single_cycle(range);
        let hmon_starting_point = Instant::now();

        // No beat happened, no error is expected.
        assert!(monitor.get_eval_handle().evaluate(hmon_starting_point));
    }

    #[test]
    fn heartbeat_monitor_no_beat_evaluate_in_range() {
        let range = range_from_ms(80, 120);
        let monitor = create_monitor_single_cycle(range);
        let hmon_starting_point = Instant::now();

        // Wait until middle of range.
        advance_to(Duration::from_millis(100), hmon_starting_point);

        // No beat happened, no error is expected.
        assert!(monitor.get_eval_handle().evaluate(hmon_starting_point));
    }

    #[test]
    fn heartbeat_monitor_no_beat_evaluate_late() {
        let range = range_from_ms(80, 120);
        let monitor = create_monitor_single_cycle(range);
        let hmon_starting_point = Instant::now();

        // Wait until late.
        advance_to(Duration::from_millis(150), hmon_starting_point);

        // No beat happened, too late error is expected.
        assert!(!monitor.get_eval_handle().evaluate(hmon_starting_point));
    }

    fn beat_eval_test(beat_time: Duration, eval_time: Duration) -> bool {
        let range = range_from_ms(80, 120);
        let monitor = create_monitor_single_cycle(range);
        let hmon_starting_point = Instant::now();

        // Wait and beat.
        advance_to(beat_time, hmon_starting_point);
        monitor.heartbeat();

        // Wait and evaluate.
        advance_to(eval_time, hmon_starting_point);
        monitor.get_eval_handle().evaluate(hmon_starting_point)
    }

    fn beat_early_test(eval_time: Duration) {
        assert!(!beat_eval_test(Duration::from_millis(25), eval_time));
    }

    #[test]
    fn heartbeat_monitor_beat_early_evaluate_early() {
        beat_early_test(Duration::from_millis(50));
    }

    #[test]
    fn heartbeat_monitor_beat_early_evaluate_in_range() {
        beat_early_test(Duration::from_millis(100));
    }

    #[test]
    fn heartbeat_monitor_beat_early_evaluate_late() {
        beat_early_test(Duration::from_millis(150));
    }

    fn beat_in_range_test(eval_time: Duration) {
        assert!(beat_eval_test(Duration::from_millis(90), eval_time));
    }

    #[test]
    fn heartbeat_monitor_beat_in_range_evaluate_in_range() {
        beat_in_range_test(Duration::from_millis(100));
    }

    #[test]
    fn heartbeat_monitor_beat_in_range_evaluate_late() {
        beat_in_range_test(Duration::from_millis(150));
    }

    #[test]
    fn heartbeat_monitor_beat_late_evaluate_late() {
        assert!(!beat_eval_test(Duration::from_millis(150), Duration::from_millis(200)));
    }

    #[test]
    fn heartbeat_monitor_beat_at_range_min() {
        assert!(beat_eval_test(Duration::from_millis(80), Duration::from_millis(80)));
    }

    #[test]
    fn heartbeat_monitor_beat_at_range_max() {
        assert!(beat_eval_test(Duration::from_millis(120), Duration::from_millis(120)));
    }

    #[test]
    fn heartbeat_monitor_beat_one_millisecond_before_range() {
        assert!(!beat_eval_test(Duration::from_millis(79), Duration::from_millis(79)));
    }

    #[test]
    fn heartbeat_monitor_beat_one_millisecond_after_range() {
        assert!(!beat_eval_test(Duration::from_millis(121), Duration::from_millis(121)));
    }

    /// Evaluates at `eval_time` without a heartbeat and returns `false` if the monitor failed.
    fn no_beat_eval_test(eval_time: Duration) -> bool {
        let monitor = create_monitor_single_cycle(range_from_ms(80, 120));
        let hmon_starting_point = Instant::now();

        advance_to(eval_time, hmon_starting_point);
        monitor.get_eval_handle().evaluate(hmon_starting_point)
    }

    #[test]
    fn heartbeat_monitor_no_beat_until_range_max() {
        assert!(no_beat_eval_test(Duration::from_millis(120)));
    }

    #[test]
    fn heartbeat_monitor_no_beat_one_millisecond_after_range() {
        assert!(!no_beat_eval_test(Duration::from_millis(121)));
    }

    fn multiple_beats_eval_test(beat_time: Duration, eval_time: Duration) {
        let range = range_from_ms(80, 120);
        let monitor = create_monitor_single_cycle(range);
        let hmon_starting_point = Instant::now();

        // Wait and beat.
        advance_to(beat_time, hmon_starting_point);
        const NUM_BEATS: usize = 10;
        for _ in 0..NUM_BEATS {
            monitor.heartbeat();
        }

        // Wait and evaluate.
        advance_to(eval_time, hmon_starting_point);
        assert!(!monitor.get_eval_handle().evaluate(hmon_starting_point));
    }

    #[test]
    fn heartbeat_monitor_multiple_beats_early_evaluate_early() {
        multiple_beats_eval_test(Duration::from_millis(25), Duration::from_millis(50))
    }

    #[test]
    fn heartbeat_monitor_multiple_beats_early_evaluate_in_range() {
        multiple_beats_eval_test(Duration::from_millis(25), Duration::from_millis(100))
    }

    #[test]
    fn heartbeat_monitor_multiple_beats_early_evaluate_late() {
        multiple_beats_eval_test(Duration::from_millis(25), Duration::from_millis(150))
    }

    #[test]
    fn heartbeat_monitor_multiple_beats_in_range_evaluate_in_range() {
        multiple_beats_eval_test(Duration::from_millis(90), Duration::from_millis(100))
    }

    #[test]
    fn heartbeat_monitor_multiple_beats_in_range_evaluate_late() {
        multiple_beats_eval_test(Duration::from_millis(90), Duration::from_millis(150))
    }

    #[test]
    fn heartbeat_monitor_multiple_beats_late_evaluate_late() {
        multiple_beats_eval_test(Duration::from_millis(150), Duration::from_millis(200))
    }

    const CYCLE: Duration = Duration::from_millis(20);

    fn create_monitor_multiple_cycles() -> HeartbeatMonitor {
        let range = range_from_ms(80, 120);
        let monitor_tag = MonitorTag::new(TAG);
        let allocator = ProtectedMemoryAllocator {};
        HeartbeatMonitorBuilder::new(range)
            .build(monitor_tag, CYCLE, &allocator)
            .unwrap()
    }

    /// Run heartbeats and evaluations in one thread, as the worker cycles do.
    /// Time moves by [`CYCLE`] until the last heartbeat.
    /// On each step, a heartbeat due at this time comes first, then `evaluate` runs.
    /// Returns the number of failed evaluations.
    fn run_cycles(monitor: &HeartbeatMonitor, beat_times_ms: &[u64], evaluate: &dyn Fn(Instant) -> bool) -> usize {
        let hmon_starting_point = Instant::now();
        let last_beat_time = Duration::from_millis(*beat_times_ms.last().unwrap());
        let mut failures = 0;

        let mut now = Duration::ZERO;
        while now < last_beat_time {
            now += CYCLE;
            advance_to(now, hmon_starting_point);
            if beat_times_ms.iter().any(|&t| Duration::from_millis(t) == now) {
                monitor.heartbeat();
            }
            if !evaluate(hmon_starting_point) {
                failures += 1;
            }
        }

        failures
    }

    #[test]
    fn heartbeat_monitor_cycle_early() {
        let monitor = create_monitor_multiple_cycles();
        let eval_handle = monitor.get_eval_handle();

        // Last heartbeat comes 40 ms early.
        let failures = run_cycles(&monitor, &[100, 200, 260], &|hmon_starting_point| {
            eval_handle.evaluate(hmon_starting_point)
        });

        assert_eq!(failures, 1);
    }

    #[test]
    fn heartbeat_monitor_cycle_in_range() {
        let monitor = create_monitor_multiple_cycles();
        let eval_handle = monitor.get_eval_handle();

        let failures = run_cycles(&monitor, &[100, 200, 300], &|hmon_starting_point| {
            eval_handle.evaluate(hmon_starting_point)
        });

        assert_eq!(failures, 0);
    }

    #[test]
    fn heartbeat_monitor_cycle_late() {
        let monitor = create_monitor_multiple_cycles();
        let eval_handle = monitor.get_eval_handle();

        // Last heartbeat comes 40 ms late.
        let failures = run_cycles(&monitor, &[100, 200, 340], &|hmon_starting_point| {
            eval_handle.evaluate(hmon_starting_point)
        });

        assert_eq!(failures, 1);
    }

    #[test]
    fn heartbeat_monitor_multiple_eval_handles() {
        let monitor = create_monitor_multiple_cycles();

        // NOTE: this is not an expected use of `get_eval_handle`.
        // It is normally used once before evaluation cycle starts.
        let failures = run_cycles(&monitor, &[100, 200, 300], &|hmon_starting_point| {
            monitor.get_eval_handle().evaluate(hmon_starting_point)
        });

        assert_eq!(failures, 0);
    }

    #[test]
    fn heartbeat_monitor_timestamp_offset() {
        let range = range_from_ms(80, 120);
        let monitor = create_monitor_single_cycle(range);

        // Move away monitor creation and HMON starting point.
        MockClock::advance(Duration::from_millis(300));
        let hmon_starting_point = Instant::now();

        // Wait and beat.
        advance_to(Duration::from_millis(90), hmon_starting_point);
        monitor.heartbeat();

        // Wait and evaluate.
        advance_to(Duration::from_millis(100), hmon_starting_point);
        assert!(monitor.get_eval_handle().evaluate(hmon_starting_point));
    }

    /// Check that a worker start at 0.5 ms does not delay a missing heartbeat past the range maximum.
    #[test]
    fn heartbeat_monitor_no_beat_after_fractional_worker_start_is_too_late() {
        let monitor = create_monitor_single_cycle(range_from_ms(80, 120));
        let eval_handle = monitor.get_eval_handle();
        let monitor_starting_point = Instant::now();
        MockClock::advance(Duration::from_micros(500));
        let hmon_starting_point = Instant::now();

        advance_to(Duration::from_millis(100), monitor_starting_point);
        monitor.heartbeat();
        assert!(eval_handle.evaluate(hmon_starting_point));

        advance_to(Duration::from_millis(220), monitor_starting_point);
        assert!(eval_handle.evaluate(hmon_starting_point));
        advance_to(Duration::from_millis(221), monitor_starting_point);
        assert!(!eval_handle.evaluate(hmon_starting_point));
    }
}

#[cfg(all(test, loom))]
mod loom_tests {
    use crate::common::{Instant, Monitor, MonitorEvaluator, TimeRange};
    use crate::heartbeat::heartbeat_monitor::test_common::{advance_to, range_from_ms, TAG};
    use crate::heartbeat::{HeartbeatMonitor, HeartbeatMonitorBuilder};
    use crate::protected_memory::ProtectedMemoryAllocator;
    use crate::tag::MonitorTag;
    use core::time::Duration;
    use loom::thread::spawn;
    use std::sync::Arc;

    fn create_monitor_single_cycle(range: TimeRange) -> Arc<HeartbeatMonitor> {
        let monitor_tag = MonitorTag::new(TAG);
        let internal_processing_cycle = Duration::from_millis(1);
        let allocator = ProtectedMemoryAllocator {};
        let monitor = HeartbeatMonitorBuilder::new(range)
            .build(monitor_tag, internal_processing_cycle, &allocator)
            .unwrap();
        Arc::new(monitor)
    }

    #[test]
    fn heartbeat_monitor_heartbeat_evaluate_too_early() {
        loom::model(|| {
            let range = range_from_ms(30, 70);
            let monitor = create_monitor_single_cycle(range);
            let hmon_starting_point = Instant::now();

            // Perform heartbeat in a separate thread.
            let monitor_clone = monitor.clone();
            let heartbeat_thread = spawn(move || monitor_clone.heartbeat());

            // Evaluate.
            // The heartbeat can come after this evaluation.
            let first_passed = monitor.get_eval_handle().evaluate(hmon_starting_point);

            heartbeat_thread.join().unwrap();

            // Exactly one of the two evaluations sees the heartbeat, which is too early.
            let second_passed = monitor.get_eval_handle().evaluate(hmon_starting_point);
            assert_ne!(first_passed, second_passed);
        });
    }

    #[test]
    fn heartbeat_monitor_heartbeat_evaluate_in_range() {
        loom::model(|| {
            let range = range_from_ms(30, 70);
            let monitor = create_monitor_single_cycle(range);
            let hmon_starting_point = Instant::now();

            // Wait until in range.
            advance_to(Duration::from_millis(50), hmon_starting_point);

            // Perform heartbeat in a separate thread.
            let monitor_clone = monitor.clone();
            let heartbeat_thread = spawn(move || monitor_clone.heartbeat());

            // Evaluate.
            assert!(monitor.get_eval_handle().evaluate(hmon_starting_point));

            heartbeat_thread.join().unwrap();
        });
    }

    #[test]
    fn heartbeat_monitor_heartbeat_evaluate_too_late() {
        loom::model(|| {
            let range = range_from_ms(30, 70);
            let monitor = create_monitor_single_cycle(range);
            let hmon_starting_point = Instant::now();

            // Wait until too late.
            advance_to(Duration::from_millis(100), hmon_starting_point);

            // Perform heartbeat in a separate thread.
            let monitor_clone = monitor.clone();
            let heartbeat_thread = spawn(move || monitor_clone.heartbeat());

            // Evaluate.
            let passed = monitor.get_eval_handle().evaluate(hmon_starting_point);

            heartbeat_thread.join().unwrap();
            assert!(!passed);
        });
    }
}
