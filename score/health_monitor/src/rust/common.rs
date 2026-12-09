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

use crate::deadline::DeadlineEvaluationError;
use crate::heartbeat::HeartbeatEvaluationError;
use crate::log::ScoreDebug;
use crate::logic::LogicEvaluationError;
use crate::tag::MonitorTag;
use core::cell::Cell;
use core::hash::Hash;
use core::marker::PhantomData;
use core::time::Duration;
use std::sync::Arc;
use std::time::Instant;

/// Range of accepted time: `<min; max>`.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub struct TimeRange {
    min: Duration,
    max: Duration,
}

impl TimeRange {
    /// Create [`TimeRange`] with specified range.
    /// Created range: `<min; max>`.
    ///
    /// # Panics
    ///
    /// `max` cannot be smaller than `min`.
    pub fn new(min: Duration, max: Duration) -> Self {
        Self::new_internal(min, max).expect("TimeRange min must be less than or equal to max")
    }

    /// Create [`TimeRange`] with specified interval and tolerance.
    /// Created range: `<interval - tolerance.min; interval + tolerance.max>`.
    ///
    /// # Panics
    ///
    /// `tolerance.min` cannot be smaller than `interval`.
    pub fn from_interval(interval: Duration, tolerance: TimeRange) -> Self {
        assert!(
            interval >= tolerance.min,
            "TimeRange interval must be greater than tolerance min"
        );
        let min = interval - tolerance.min;
        let max = interval + tolerance.max;
        Self { min, max }
    }

    /// Returns the lower bound.
    pub const fn min(&self) -> Duration {
        self.min
    }

    /// Returns the upper bound.
    pub const fn max(&self) -> Duration {
        self.max
    }

    /// Create new [`TimeRange`].
    /// [`None`] if `max` is smaller than `min`.
    pub(crate) fn new_internal(min: Duration, max: Duration) -> Option<Self> {
        if min <= max {
            Some(Self { min, max })
        } else {
            None
        }
    }
}

/// A monitor with an evaluation handle available.
pub(crate) trait Monitor {
    /// Get an evaluation handle for this monitor.
    ///
    /// # NOTE
    ///
    /// This evaluation handle is intended to be called from a background thread periodically.
    fn get_eval_handle(&self) -> MonitorEvalHandle;
}

/// Errors that can occur during monitor evaluation.
/// Contains failing monitor type.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash, ScoreDebug)]
#[allow(dead_code)]
pub(crate) enum MonitorEvaluationError {
    Deadline(DeadlineEvaluationError),
    Heartbeat(HeartbeatEvaluationError),
    Logic(LogicEvaluationError),
}

impl From<DeadlineEvaluationError> for MonitorEvaluationError {
    fn from(value: DeadlineEvaluationError) -> Self {
        MonitorEvaluationError::Deadline(value)
    }
}

impl From<HeartbeatEvaluationError> for MonitorEvaluationError {
    fn from(value: HeartbeatEvaluationError) -> Self {
        MonitorEvaluationError::Heartbeat(value)
    }
}

impl From<LogicEvaluationError> for MonitorEvaluationError {
    fn from(value: LogicEvaluationError) -> Self {
        MonitorEvaluationError::Logic(value)
    }
}

/// Trait for evaluating monitors and reporting errors to be used by HealthMonitor.
pub(crate) trait MonitorEvaluator {
    /// Run monitor evaluation.
    ///
    /// - `hmon_starting_point` - starting point of all monitors.
    /// - `on_error` - error handling, containing tag of failing object and error code.
    fn evaluate(&self, hmon_starting_point: Instant, on_error: &mut dyn FnMut(&MonitorTag, MonitorEvaluationError));
}

/// Handle to a monitor evaluator, allowing for dynamic dispatch.
pub(crate) struct MonitorEvalHandle {
    inner: Arc<dyn MonitorEvaluator + Send + Sync>,
}

impl MonitorEvalHandle {
    pub(crate) fn new<T: MonitorEvaluator + Send + Sync + 'static>(inner: Arc<T>) -> Self {
        Self { inner }
    }
}

impl MonitorEvaluator for MonitorEvalHandle {
    fn evaluate(&self, hmon_starting_point: Instant, on_error: &mut dyn FnMut(&MonitorTag, MonitorEvaluationError)) {
        self.inner.evaluate(hmon_starting_point, on_error)
    }
}

/// Get offset between two time points.
/// [`None`] is returned if `later_time_point` is actually earlier than `earlier_time_point`.
pub(crate) fn time_offset<T>(later_time_point: Instant, earlier_time_point: Instant) -> Option<T>
where
    T: TryFrom<u128>,
    <T as TryFrom<u128>>::Error: core::fmt::Debug,
{
    let duration_since = later_time_point.checked_duration_since(earlier_time_point)?;
    Some(duration_to_int(duration_since))
}

/// Get duration as an integer containing milliseconds.
pub(crate) fn duration_to_int<T>(duration: Duration) -> T
where
    T: TryFrom<u128>,
    <T as TryFrom<u128>>::Error: core::fmt::Debug,
{
    let millis = duration.as_millis();
    T::try_from(millis).expect("Duration is too big for the integer of this type")
}

/// Marker for disabling [`Sync`].
pub(crate) type PhantomUnsync = PhantomData<Cell<()>>;

#[cfg(not(loom))]
pub use core::sync::atomic::{AtomicU64, Ordering};
#[cfg(loom)]
pub use loom::sync::atomic::{AtomicU64, Ordering};

#[cfg(all(test, not(loom)))]
mod tests {
    use crate::common::{duration_to_int, time_offset, TimeRange};
    use core::time::Duration;
    use std::time::Instant;

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__time_granularity")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that a range of 100 ms to 200 ms keeps its minimum and maximum.")]
    #[test]
    fn time_range_new_valid() {
        let min = Duration::from_millis(100);
        let max = Duration::from_millis(200);
        let range = TimeRange::new(min, max);
        assert_eq!(range.min(), min);
        assert_eq!(range.max(), max);
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_time_range")]
    // #[record_property("TestType", "fault-injection")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that creating a time range with a minimum above its maximum panics.")]
    #[test]
    #[should_panic(expected = "TimeRange min must be less than or equal to max")]
    fn time_range_new_wrong_order() {
        let min = Duration::from_millis(200);
        let max = Duration::from_millis(100);
        let _ = TimeRange::new(min, max);
    }

    #[test]
    fn time_range_from_interval_valid() {
        let interval = Duration::from_millis(100);
        let tolerance = TimeRange::new(Duration::from_millis(20), Duration::from_millis(50));
        let range = TimeRange::from_interval(interval, tolerance);
        assert_eq!(range.min(), interval - tolerance.min());
        assert_eq!(range.max(), interval + tolerance.max());
    }

    #[test]
    #[should_panic(expected = "TimeRange interval must be greater than tolerance min")]
    fn time_range_from_interval_lower_too_large() {
        let interval = Duration::from_millis(100);
        let tolerance = TimeRange::new(Duration::from_millis(200), Duration::from_millis(300));
        let _ = TimeRange::from_interval(interval, tolerance);
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monotonic_time")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that the offset from a monitor start to a later health monitor start is below 10 ms.")]
    #[test]
    fn time_offset_valid() {
        let monitor_starting_point = Instant::now();
        let hmon_starting_point = Instant::now();
        let result = time_offset::<u32>(hmon_starting_point, monitor_starting_point);
        // Allow small offset.
        assert!(result.is_some_and(|o| o < 10));
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monotonic_time")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "error-guessing")]
    // #[record_property("Description", "Check that a health monitor start before the monitor start gives no offset.")]
    #[test]
    fn time_offset_wrong_order() {
        let hmon_starting_point = Instant::now();
        let monitor_starting_point = Instant::now();
        let result = time_offset::<u32>(hmon_starting_point, monitor_starting_point);
        assert!(result.is_none());
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__fail_silent")]
    // #[record_property("TestType", "fault-injection")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that an offset of 100 days, which does not fit 32 bits of milliseconds, panics.")]
    #[test]
    #[should_panic(expected = "Duration is too big for the integer of this type")]
    fn time_offset_diff_too_large() {
        const HUNDRED_DAYS_AS_SECS: u64 = 100 * 24 * 60 * 60;
        let monitor_starting_point = Instant::now();
        let hmon_starting_point = Instant::now()
            .checked_add(Duration::from_secs(HUNDRED_DAYS_AS_SECS))
            .unwrap();
        let _ = time_offset::<u32>(hmon_starting_point, monitor_starting_point);
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__time_granularity")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that a duration converts to its number of whole milliseconds.")]
    #[test]
    fn duration_to_int_valid() {
        let result: u32 = duration_to_int(Duration::from_millis(1234));
        assert_eq!(result, 1234);
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__fail_silent")]
    // #[record_property("TestType", "fault-injection")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a duration of 100 days, which does not fit 32 bits of milliseconds, panics.")]
    #[test]
    #[should_panic(expected = "Duration is too big for the integer of this type")]
    fn duration_to_int_too_large() {
        const HUNDRED_DAYS_AS_SECS: u64 = 100 * 24 * 60 * 60;
        let _result: u32 = duration_to_int(Duration::from_secs(HUNDRED_DAYS_AS_SECS));
    }
}
