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
    duration_to_int, is_whole_millis, time_offset, Monitor, MonitorEvalHandle, MonitorEvaluator, TimeRange,
};
use crate::health_monitor::HealthMonitorError;
use crate::heartbeat::heartbeat_state::HeartbeatState;
use crate::log::{error, warn};
use crate::protected_memory::ProtectedMemoryAllocator;
use crate::tag::MonitorTag;
use core::sync::atomic::{AtomicU64, Ordering};
use core::time::Duration;
use score_log::ScoreDebug;
use std::sync::Arc;
use std::time::Instant;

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
    ) -> Result<HeartbeatMonitor, HealthMonitorError> {
        // `as_millis()` would truncate parts of a millisecond.
        if !is_whole_millis(self.range.min) || !is_whole_millis(self.range.max) {
            error!(
                "Heartbeat monitor {:?} range {:?} to {:?} must be whole milliseconds.",
                monitor_tag, self.range.min, self.range.max
            );
            return Err(HealthMonitorError::InvalidArgument);
        }
        // The monitor holds the range in `u64` milliseconds.
        let largest_range = Duration::from_millis(u64::MAX);
        if self.range.max > largest_range {
            error!(
                "Heartbeat monitor {:?} range maximum {:?} must be at most {:?}",
                monitor_tag, self.range.max, largest_range
            );
            return Err(HealthMonitorError::InvalidArgument);
        }
        // Same as 2 * min <= cycle, without a multiplication that overflows for a large minimum.
        if self.range.min <= internal_processing_cycle / 2 {
            error!(
                "Heartbeat monitor {:?} Internal processing cycle duration {:?} must be shorter than two shortest allowed ranges {:?}",
                monitor_tag,
                internal_processing_cycle,
                self.range.min
            );
            return Err(HealthMonitorError::InvalidArgument);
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

        // Get current timestamp, with offset to HMON time.
        let offset = time_offset(hmon_starting_point, self.monitor_starting_point)
            .expect("HMON starting point is earlier than monitor starting point");
        let monitor_now = offset + duration_to_int::<u64>(hmon_starting_point.elapsed());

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
    /// A bound beyond `u64::MAX` milliseconds saturates, as the monitor time never reaches it.
    fn offset(&self, timestamp: u64) -> Self {
        Self::new(self.min.saturating_add(timestamp), self.max.saturating_add(timestamp))
    }
}

impl From<TimeRange> for InternalRange {
    fn from(value: TimeRange) -> Self {
        let min = duration_to_int(value.min);
        let max = duration_to_int(value.max);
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
    use crate::common::TimeRange;
    use core::time::Duration;
    use std::thread::sleep;
    use std::time::Instant;

    pub(super) const TAG: &str = "heartbeat_monitor";

    pub(super) fn sleep_until(target: Duration, start: Instant) {
        let elapsed = start.elapsed();
        let diff = target.saturating_sub(elapsed);
        sleep(diff)
    }

    pub(super) fn range_from_ms(min: u64, max: u64) -> TimeRange {
        TimeRange::new(Duration::from_millis(min), Duration::from_millis(max))
    }
}

#[score_testing_macros::test_mod_with_log]
#[cfg(all(test, not(loom)))]
mod tests {
    use crate::common::{Monitor, MonitorEvaluator, TimeRange};
    use crate::health_monitor::HealthMonitorError;
    use crate::heartbeat::heartbeat_monitor::test_common::{range_from_ms, sleep_until, TAG};
    use crate::heartbeat::{HeartbeatMonitor, HeartbeatMonitorBuilder};
    use crate::protected_memory::ProtectedMemoryAllocator;
    use crate::tag::MonitorTag;
    use core::sync::atomic::{AtomicBool, Ordering};
    use core::time::Duration;
    use std::sync::Arc;
    use std::thread::{sleep, spawn};
    use std::time::Instant;

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_cfg")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a cycle of 100 ms is accepted for a range minimum of 500 ms, whose double is 1000 ms.")]
    #[test]
    fn heartbeat_monitor_builder_build_ok() {
        let range = TimeRange::new(Duration::from_millis(500), Duration::from_millis(1000));
        let monitor_tag = MonitorTag::from("heartbeat_monitor");
        let internal_processing_cycle = Duration::from_millis(100);
        let allocator = ProtectedMemoryAllocator {};
        let result = HeartbeatMonitorBuilder::new(range).build(monitor_tag, internal_processing_cycle, &allocator);
        assert!(result.is_ok());
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_cfg")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a cycle equal to twice the range minimum is rejected.")]
    #[test]
    fn heartbeat_monitor_builder_build_invalid_internal_processing_cycle() {
        let range = TimeRange::new(Duration::from_millis(500), Duration::from_millis(1000));
        let monitor_tag = MonitorTag::from("heartbeat_monitor");
        let internal_processing_cycle = Duration::from_millis(1000);
        let allocator = ProtectedMemoryAllocator {};
        let result = HeartbeatMonitorBuilder::new(range).build(monitor_tag, internal_processing_cycle, &allocator);
        assert!(result.is_err_and(|e| e == HealthMonitorError::InvalidArgument));
    }

    fn build_with_cycle(
        range: TimeRange,
        internal_processing_cycle: Duration,
    ) -> Result<HeartbeatMonitor, HealthMonitorError> {
        let allocator = ProtectedMemoryAllocator {};
        HeartbeatMonitorBuilder::new(range).build(MonitorTag::from(TAG), internal_processing_cycle, &allocator)
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_cfg")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a cycle one millisecond below twice the range minimum is accepted.")]
    #[test]
    fn heartbeat_builder_accepts_cycle_shorter_than_twice_range_min() {
        assert!(build_with_cycle(range_from_ms(500, 1000), Duration::from_millis(999)).is_ok());
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_cfg")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a cycle above twice the range minimum fails with InvalidArgument.")]
    #[test]
    fn heartbeat_builder_rejects_cycle_longer_than_twice_range_min() {
        let result = build_with_cycle(range_from_ms(500, 1000), Duration::from_millis(1001));
        assert_eq!(result.err(), Some(HealthMonitorError::InvalidArgument));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_cfg")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that the largest range minimum is accepted without an overflow.")]
    #[test]
    fn heartbeat_builder_accepts_largest_range_min_without_overflow() {
        let largest = u64::MAX;
        let monitor = build_with_cycle(range_from_ms(largest - 1, largest), Duration::from_millis(1)).unwrap();

        // The evaluation adds the time since the monitor start to the range.
        sleep(Duration::from_millis(2));
        assert!(monitor.get_eval_handle().evaluate(Instant::now()));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_cfg")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a range maximum above u64::MAX milliseconds fails with InvalidArgument.")]
    #[test]
    fn heartbeat_builder_rejects_range_max_beyond_the_largest_milliseconds() {
        let largest = Duration::from_millis(u64::MAX);
        let cycle = Duration::from_millis(1);
        for range in [
            TimeRange::new(largest, largest + Duration::from_millis(1)),
            TimeRange::new(Duration::from_secs(u64::MAX), Duration::from_secs(u64::MAX)),
        ] {
            assert_eq!(
                build_with_cycle(range, cycle).err(),
                Some(HealthMonitorError::InvalidArgument)
            );
        }
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_sub_ms")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a range minimum or maximum that is not a whole number of milliseconds fails with InvalidArgument.")]
    #[test]
    fn heartbeat_builder_rejects_sub_millisecond_range() {
        let cycle = Duration::from_millis(100);
        let min_with_fraction = TimeRange::new(Duration::from_micros(500_500), Duration::from_millis(1000));
        assert_eq!(
            build_with_cycle(min_with_fraction, cycle).err(),
            Some(HealthMonitorError::InvalidArgument)
        );
        let max_with_fraction = TimeRange::new(Duration::from_millis(500), Duration::from_micros(1_000_500));
        assert_eq!(
            build_with_cycle(max_with_fraction, cycle).err(),
            Some(HealthMonitorError::InvalidArgument)
        );
    }

    fn create_monitor_single_cycle(range: TimeRange) -> HeartbeatMonitor {
        let monitor_tag = MonitorTag::from(TAG);
        let internal_processing_cycle = Duration::from_millis(1);
        let allocator = ProtectedMemoryAllocator {};
        HeartbeatMonitorBuilder::new(range)
            .build(monitor_tag, internal_processing_cycle, &allocator)
            .unwrap()
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_too_late, comp_req__health_monitor__time_range_bounds")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a missing heartbeat passes when evaluated before the range.")]
    #[test]
    fn heartbeat_monitor_no_beat_evaluate_early() {
        let range = range_from_ms(80, 120);
        let monitor = create_monitor_single_cycle(range);
        let hmon_starting_point = Instant::now();

        // No beat happened, no error is expected.
        assert!(monitor.get_eval_handle().evaluate(hmon_starting_point));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_too_late, comp_req__health_monitor__time_range_bounds")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a missing heartbeat passes when evaluated inside the range.")]
    #[test]
    #[cfg_attr(miri, ignore)]
    fn heartbeat_monitor_no_beat_evaluate_in_range() {
        let range = range_from_ms(80, 120);
        let monitor = create_monitor_single_cycle(range);
        let hmon_starting_point = Instant::now();

        // Wait until middle of range.
        sleep_until(Duration::from_millis(100), hmon_starting_point);

        // No beat happened, no error is expected.
        assert!(monitor.get_eval_handle().evaluate(hmon_starting_point));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_too_late, comp_req__health_monitor__detect_latency")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that an evaluation after the range without a heartbeat fails.")]
    #[test]
    fn heartbeat_monitor_no_beat_evaluate_late() {
        let range = range_from_ms(80, 120);
        let monitor = create_monitor_single_cycle(range);
        let hmon_starting_point = Instant::now();

        // Wait until late.
        sleep_until(Duration::from_millis(150), hmon_starting_point);

        // No beat happened, too late error is expected.
        assert!(!monitor.get_eval_handle().evaluate(hmon_starting_point));
    }

    fn beat_eval_test(beat_time: Duration, eval_time: Duration) -> bool {
        let range = range_from_ms(80, 120);
        let monitor = create_monitor_single_cycle(range);
        let hmon_starting_point = Instant::now();

        // Wait and beat.
        sleep_until(beat_time, hmon_starting_point);
        monitor.heartbeat();

        // Wait and evaluate.
        sleep_until(eval_time, hmon_starting_point);
        monitor.get_eval_handle().evaluate(hmon_starting_point)
    }

    fn beat_early_test(eval_time: Duration) {
        assert!(!beat_eval_test(Duration::from_millis(25), eval_time));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_too_early, comp_req__health_monitor__time_range_bounds")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that an evaluation before the range of a heartbeat before the range fails.")]
    #[test]
    fn heartbeat_monitor_beat_early_evaluate_early() {
        beat_early_test(Duration::from_millis(50));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_too_early, comp_req__health_monitor__time_range_bounds")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that an evaluation inside the range of a heartbeat before the range fails.")]
    #[test]
    fn heartbeat_monitor_beat_early_evaluate_in_range() {
        beat_early_test(Duration::from_millis(100));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_too_early")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that an evaluation after the range of a heartbeat before the range fails.")]
    #[test]
    fn heartbeat_monitor_beat_early_evaluate_late() {
        beat_early_test(Duration::from_millis(150));
    }

    fn beat_in_range_test(eval_time: Duration) {
        assert!(beat_eval_test(Duration::from_millis(90), eval_time));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_too_early, comp_req__health_monitor__hb_too_late")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that a heartbeat inside the range passes.")]
    #[test]
    fn heartbeat_monitor_beat_in_range_evaluate_in_range() {
        beat_in_range_test(Duration::from_millis(100));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_too_early, comp_req__health_monitor__hb_too_late")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that a heartbeat inside the range passes when evaluated after the range.")]
    #[test]
    fn heartbeat_monitor_beat_in_range_evaluate_late() {
        beat_in_range_test(Duration::from_millis(150));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_too_late, comp_req__health_monitor__time_range_bounds")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that an evaluation of a heartbeat after the range fails.")]
    #[test]
    fn heartbeat_monitor_beat_late_evaluate_late() {
        assert!(!beat_eval_test(Duration::from_millis(150), Duration::from_millis(200)));
    }

    fn multiple_beats_eval_test(beat_time: Duration, eval_time: Duration) {
        let range = range_from_ms(80, 120);
        let monitor = create_monitor_single_cycle(range);
        let hmon_starting_point = Instant::now();

        // Wait and beat.
        sleep_until(beat_time, hmon_starting_point);
        const NUM_BEATS: usize = 10;
        for _ in 0..NUM_BEATS {
            monitor.heartbeat();
        }

        // Wait and evaluate.
        sleep_until(eval_time, hmon_starting_point);
        assert!(!monitor.get_eval_handle().evaluate(hmon_starting_point));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_multiple")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that an evaluation before the range of ten heartbeats before the range in one cycle fails.")]
    #[test]
    fn heartbeat_monitor_multiple_beats_early_evaluate_early() {
        multiple_beats_eval_test(Duration::from_millis(25), Duration::from_millis(50))
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_multiple")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that an evaluation inside the range of ten heartbeats before the range in one cycle fails.")]
    #[test]
    fn heartbeat_monitor_multiple_beats_early_evaluate_in_range() {
        multiple_beats_eval_test(Duration::from_millis(25), Duration::from_millis(100))
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_multiple")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that an evaluation after the range of ten heartbeats before the range in one cycle fails.")]
    #[test]
    fn heartbeat_monitor_multiple_beats_early_evaluate_late() {
        multiple_beats_eval_test(Duration::from_millis(25), Duration::from_millis(150))
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_multiple")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that an evaluation inside the range of ten heartbeats inside the range in one cycle fails.")]
    #[test]
    fn heartbeat_monitor_multiple_beats_in_range_evaluate_in_range() {
        multiple_beats_eval_test(Duration::from_millis(90), Duration::from_millis(100))
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_multiple")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that an evaluation after the range of ten heartbeats inside the range in one cycle fails.")]
    #[test]
    fn heartbeat_monitor_multiple_beats_in_range_evaluate_late() {
        multiple_beats_eval_test(Duration::from_millis(90), Duration::from_millis(150))
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_multiple")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that an evaluation after the range of ten heartbeats after the range in one cycle fails.")]
    #[test]
    fn heartbeat_monitor_multiple_beats_late_evaluate_late() {
        multiple_beats_eval_test(Duration::from_millis(150), Duration::from_millis(200))
    }

    fn create_monitor_multiple_cycles(cycle: Duration) -> Arc<HeartbeatMonitor> {
        let range = range_from_ms(80, 120);
        let monitor_tag = MonitorTag::from(TAG);
        let allocator = ProtectedMemoryAllocator {};
        let monitor = HeartbeatMonitorBuilder::new(range)
            .build(monitor_tag, cycle, &allocator)
            .unwrap();
        Arc::new(monitor)
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_too_early")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that a heartbeat 60 ms after the last accepted one fails an evaluation.")]
    #[test]
    #[cfg_attr(miri, ignore)]
    fn heartbeat_monitor_cycle_early() {
        let cycle = Duration::from_millis(20);
        let monitor = create_monitor_multiple_cycles(cycle);
        let hmon_starting_point = Instant::now();

        // Run heartbeat thread.
        let monitor_clone = monitor.clone();
        let heartbeat_finished = Arc::new(AtomicBool::new(false));
        let heartbeat_finished_clone = heartbeat_finished.clone();
        let heartbeat_thread = spawn(move || {
            const NUM_BEATS: u32 = 3;
            const BEAT_INTERVAL: Duration = Duration::from_millis(100);
            for i in 1..NUM_BEATS {
                sleep_until(i * BEAT_INTERVAL, hmon_starting_point);
                monitor_clone.heartbeat();
            }

            // Perform a last heartbeat in shorter interval.
            sleep_until(
                NUM_BEATS * BEAT_INTERVAL - Duration::from_millis(40),
                hmon_starting_point,
            );
            monitor_clone.heartbeat();

            heartbeat_finished_clone.store(true, Ordering::Release);
        });

        // Run evaluation thread.
        let eval_handle = monitor.get_eval_handle();
        let mut failed = false;
        while !heartbeat_finished.load(Ordering::Acquire) {
            sleep(cycle);
            failed |= !eval_handle.evaluate(hmon_starting_point);
        }

        heartbeat_thread.join().unwrap();
        // The last heartbeat can come after the last evaluation of the loop.
        failed |= !eval_handle.evaluate(hmon_starting_point);
        // Too early error is expected.
        assert!(failed);
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_too_early, comp_req__health_monitor__hb_too_late")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that a heartbeat every 100 ms inside the range never fails.")]
    #[test]
    #[cfg_attr(miri, ignore)]
    fn heartbeat_monitor_cycle_in_range() {
        let cycle = Duration::from_millis(20);
        let monitor = create_monitor_multiple_cycles(cycle);
        let hmon_starting_point = Instant::now();

        // Run heartbeat thread.
        let monitor_clone = monitor.clone();
        let heartbeat_finished = Arc::new(AtomicBool::new(false));
        let heartbeat_finished_clone = heartbeat_finished.clone();
        let heartbeat_thread = spawn(move || {
            const NUM_BEATS: u32 = 3;
            const BEAT_INTERVAL: Duration = Duration::from_millis(100);
            for i in 1..=NUM_BEATS {
                sleep_until(i * BEAT_INTERVAL, hmon_starting_point);
                monitor_clone.heartbeat();
            }
            heartbeat_finished_clone.store(true, Ordering::Release);
        });

        // Run evaluation thread.
        let eval_handle = monitor.get_eval_handle();
        while !heartbeat_finished.load(Ordering::Acquire) {
            sleep(cycle);
            // No error is expected.
            assert!(eval_handle.evaluate(hmon_starting_point));
        }

        heartbeat_thread.join().unwrap();
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_too_late")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that a heartbeat 140 ms after the last accepted one fails an evaluation.")]
    #[test]
    #[cfg_attr(miri, ignore)]
    fn heartbeat_monitor_cycle_late() {
        let cycle = Duration::from_millis(20);
        let monitor = create_monitor_multiple_cycles(cycle);
        let hmon_starting_point = Instant::now();

        // Run heartbeat thread.
        let monitor_clone = monitor.clone();
        let heartbeat_finished = Arc::new(AtomicBool::new(false));
        let heartbeat_finished_clone = heartbeat_finished.clone();
        let heartbeat_thread = spawn(move || {
            const NUM_BEATS: u32 = 3;
            const BEAT_INTERVAL: Duration = Duration::from_millis(100);
            for i in 1..NUM_BEATS {
                sleep_until(i * BEAT_INTERVAL, hmon_starting_point);
                monitor_clone.heartbeat();
            }

            // Perform a last heartbeat in shorter interval.
            sleep_until(
                NUM_BEATS * BEAT_INTERVAL + Duration::from_millis(40),
                hmon_starting_point,
            );
            monitor_clone.heartbeat();

            heartbeat_finished_clone.store(true, Ordering::Release);
        });

        // Run evaluation thread.
        let eval_handle = monitor.get_eval_handle();
        let mut failed = false;
        while !heartbeat_finished.load(Ordering::Acquire) {
            sleep(cycle);
            failed |= !eval_handle.evaluate(hmon_starting_point);
        }

        heartbeat_thread.join().unwrap();
        // The last heartbeat can come after the last evaluation of the loop.
        failed |= !eval_handle.evaluate(hmon_starting_point);
        // No heartbeat or too late error is expected.
        assert!(failed);
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__concurrency")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "error-guessing")]
    // #[record_property("Description", "Check that regular heartbeats on one thread never fail evaluations through a new evaluation handle on another thread.")]
    #[test]
    #[cfg_attr(miri, ignore)]
    fn heartbeat_monitor_multiple_eval_handles() {
        let cycle = Duration::from_millis(20);
        let monitor = create_monitor_multiple_cycles(cycle);
        let hmon_starting_point = Instant::now();

        // Run heartbeat thread.
        let monitor_clone = monitor.clone();
        let heartbeat_finished = Arc::new(AtomicBool::new(false));
        let heartbeat_finished_clone = heartbeat_finished.clone();
        let heartbeat_thread = spawn(move || {
            const NUM_BEATS: u32 = 3;
            const BEAT_INTERVAL: Duration = Duration::from_millis(100);
            for i in 1..=NUM_BEATS {
                sleep_until(i * BEAT_INTERVAL, hmon_starting_point);
                monitor_clone.heartbeat();
            }
            heartbeat_finished_clone.store(true, Ordering::Release);
        });

        // Run evaluation thread.
        while !heartbeat_finished.load(Ordering::Acquire) {
            sleep(cycle);
            // NOTE: this is not an expected use of `get_eval_handle`.
            // It is normally used once before evaluation cycle starts.
            assert!(monitor.get_eval_handle().evaluate(hmon_starting_point));
        }

        heartbeat_thread.join().unwrap();
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_too_early, comp_req__health_monitor__hb_too_late")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that the first range starts when the health monitor starts and not when the monitor is created.")]
    #[test]
    fn heartbeat_monitor_timestamp_offset() {
        let range = range_from_ms(80, 120);
        let monitor = create_monitor_single_cycle(range);

        // Move away monitor creation and HMON starting point.
        sleep(Duration::from_millis(300));
        let hmon_starting_point = Instant::now();

        // Wait and beat.
        sleep_until(Duration::from_millis(90), hmon_starting_point);
        monitor.heartbeat();

        // Wait and evaluate.
        sleep_until(Duration::from_millis(100), hmon_starting_point);
        assert!(monitor.get_eval_handle().evaluate(hmon_starting_point));
    }
}

#[cfg(all(test, loom))]
mod loom_tests {
    use crate::common::{Monitor, MonitorEvaluator, TimeRange};
    use crate::heartbeat::heartbeat_monitor::test_common::{range_from_ms, sleep_until, TAG};
    use crate::heartbeat::{HeartbeatMonitor, HeartbeatMonitorBuilder};
    use crate::protected_memory::ProtectedMemoryAllocator;
    use crate::tag::MonitorTag;
    use core::time::Duration;
    use loom::thread::spawn;
    use std::sync::Arc;
    use std::time::Instant;

    fn create_monitor_single_cycle(range: TimeRange) -> Arc<HeartbeatMonitor> {
        let monitor_tag = MonitorTag::from(TAG);
        let internal_processing_cycle = Duration::from_millis(1);
        let allocator = ProtectedMemoryAllocator {};
        let monitor = HeartbeatMonitorBuilder::new(range)
            .build(monitor_tag, internal_processing_cycle, &allocator)
            .unwrap();
        Arc::new(monitor)
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_too_early, comp_req__health_monitor__concurrency")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "error-guessing")]
    // #[record_property("Description", "Check that a heartbeat on another thread before the range fails one of two evaluations, in every interleaving.")]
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

            // One of the two evaluations sees the heartbeat, which is too early.
            let second_passed = monitor.get_eval_handle().evaluate(hmon_starting_point);
            assert!(!first_passed || !second_passed);
        });
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__concurrency")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "error-guessing")]
    // #[record_property("Description", "Check that a heartbeat on another thread inside the range never fails the evaluation, in every interleaving.")]
    #[test]
    fn heartbeat_monitor_heartbeat_evaluate_in_range() {
        loom::model(|| {
            let range = range_from_ms(30, 70);
            let monitor = create_monitor_single_cycle(range);
            let hmon_starting_point = Instant::now();

            // Wait until in range.
            sleep_until(Duration::from_millis(50), hmon_starting_point);

            // Perform heartbeat in a separate thread.
            let monitor_clone = monitor.clone();
            let heartbeat_thread = spawn(move || monitor_clone.heartbeat());

            // Evaluate.
            assert!(monitor.get_eval_handle().evaluate(hmon_starting_point));

            heartbeat_thread.join().unwrap();
        });
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__hb_too_late, comp_req__health_monitor__concurrency")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "error-guessing")]
    // #[record_property("Description", "Check that an evaluation after the range fails in every interleaving with a heartbeat on another thread.")]
    #[test]
    fn heartbeat_monitor_heartbeat_evaluate_too_late() {
        loom::model(|| {
            let range = range_from_ms(30, 70);
            let monitor = create_monitor_single_cycle(range);
            let hmon_starting_point = Instant::now();

            // Wait until too late.
            sleep_until(Duration::from_millis(100), hmon_starting_point);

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
