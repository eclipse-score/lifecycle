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

use crate::error::ErrorCode;
use crate::log::fatal;
use core::cell::Cell;
use core::hash::Hash;
use core::marker::PhantomData;
use core::time::Duration;
use std::sync::Arc;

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
    #[deprecated(note = "use `TimeRange::from_range` instead")]
    pub fn new(min: Duration, max: Duration) -> Self {
        Self::from_range(min, max).expect("TimeRange min must be less than or equal to max")
    }

    /// Create [`TimeRange`] with specified range.
    /// Created range: `<min; max>`.
    ///
    /// # Errors
    ///
    /// [`ErrorCode::InvalidArgument`] if `max` is smaller than `min`.
    pub fn from_range(min: Duration, max: Duration) -> Result<Self, ErrorCode> {
        if min > max {
            return Err(ErrorCode::InvalidArgument);
        }
        Ok(Self { min, max })
    }

    /// Create [`TimeRange`] with specified interval and tolerance.
    /// Created range: `<interval - tolerance.min; interval + tolerance.max>`.
    ///
    /// # Errors
    ///
    /// - [`ErrorCode::InvalidArgument`] - `interval` is smaller than `tolerance.min`.
    /// - [`ErrorCode::InvalidArgument`] - `interval + tolerance.max` overflows.
    pub fn from_interval(interval: Duration, tolerance: TimeRange) -> Result<Self, ErrorCode> {
        let min = interval.checked_sub(tolerance.min).ok_or(ErrorCode::InvalidArgument)?;
        let max = interval.checked_add(tolerance.max).ok_or(ErrorCode::InvalidArgument)?;
        Ok(Self { min, max })
    }

    /// Returns the lower bound.
    pub const fn min(&self) -> Duration {
        self.min
    }

    /// Returns the upper bound.
    pub const fn max(&self) -> Duration {
        self.max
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

/// Trait for evaluating monitors, to be used by HealthMonitor.
pub(crate) trait MonitorEvaluator {
    /// Run monitor evaluation.
    /// A failing monitor logs its failure with its tag.
    ///
    /// - `hmon_starting_point` - starting point of all monitors.
    ///
    /// Returns `false` if the monitor failed.
    fn evaluate(&self, hmon_starting_point: Instant) -> bool;
}

/// Handle to a monitor evaluator behind a trait object.
/// Clones share the evaluator.
#[derive(Clone)]
pub(crate) struct MonitorEvalHandle {
    inner: Arc<dyn MonitorEvaluator + Send + Sync>,
}

impl MonitorEvalHandle {
    pub(crate) fn new<T: MonitorEvaluator + Send + Sync + 'static>(inner: Arc<T>) -> Self {
        Self { inner }
    }
}

impl MonitorEvaluator for MonitorEvalHandle {
    fn evaluate(&self, hmon_starting_point: Instant) -> bool {
        self.inner.evaluate(hmon_starting_point)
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

/// Returns whether `duration` has no part below one millisecond.
pub(crate) fn is_whole_millis(duration: Duration) -> bool {
    duration.subsec_nanos().is_multiple_of(1_000_000)
}

/// Logs `message` and terminates the process.
/// A panic would unwind only the calling thread.
/// The worker would keep sending alive notifications.
#[cold]
pub(crate) fn abort_on_internal_error(message: &str) -> ! {
    // A logger can panic, for example when a write to stdout fails.
    // The panic must not skip the abort.
    let _ = std::panic::catch_unwind(|| fatal!("{}", message));
    std::process::abort()
}

/// Marker for disabling [`Sync`].
pub(crate) type PhantomUnsync = PhantomData<Cell<()>>;

#[cfg(not(loom))]
pub use core::sync::atomic::{AtomicU64, Ordering};
#[cfg(loom)]
pub use loom::sync::atomic::{AtomicU64, Ordering};

#[cfg(test)]
pub(crate) use crate::mock_time::{timed_wait, Instant};
#[cfg(not(test))]
pub(crate) use std::time::Instant;

/// Runs `wait`, a timed wait of at most `timeout`.
#[cfg(not(test))]
pub(crate) fn timed_wait<R>(timeout: Duration, wait: impl FnOnce(Duration) -> R) -> R {
    wait(timeout)
}

#[cfg(all(test, not(loom)))]
mod tests {
    use crate::common::{abort_on_internal_error, duration_to_int, time_offset, Instant, TimeRange};
    use crate::death_test::assert_aborts;
    use crate::error::ErrorCode;
    use crate::mock_time::MockClock;
    use core::time::Duration;
    use score_log::{LevelFilter, Log, Metadata, Record};

    /// Logger that panics on each record, as `println!` does when a write to stdout fails.
    struct PanickingLogger;

    impl Log for PanickingLogger {
        fn enabled(&self, _metadata: &Metadata) -> bool {
            true
        }

        fn context(&self) -> &str {
            "TEST"
        }

        fn log(&self, _record: &Record) {
            panic!("log write failed");
        }

        fn flush(&self) {}
    }

    #[test]
    #[allow(deprecated)]
    fn time_range_new_valid() {
        let min = Duration::from_millis(100);
        let max = Duration::from_millis(200);
        let range = TimeRange::new(min, max);
        assert_eq!(range.min(), min);
        assert_eq!(range.max(), max);
    }

    #[test]
    #[allow(deprecated)]
    #[should_panic(expected = "TimeRange min must be less than or equal to max")]
    fn time_range_new_wrong_order() {
        let min = Duration::from_millis(200);
        let max = Duration::from_millis(100);
        let _ = TimeRange::new(min, max);
    }

    #[test]
    fn time_range_from_range_valid() {
        let min = Duration::from_millis(100);
        let max = Duration::from_millis(200);
        let range = TimeRange::from_range(min, max).unwrap();
        assert_eq!(range.min(), min);
        assert_eq!(range.max(), max);
    }

    #[test]
    fn time_range_from_range_wrong_order() {
        let min = Duration::from_millis(200);
        let max = Duration::from_millis(100);
        assert_eq!(TimeRange::from_range(min, max), Err(ErrorCode::InvalidArgument));
    }

    #[test]
    fn time_range_from_interval_valid() {
        let interval = Duration::from_millis(100);
        let tolerance = TimeRange::from_range(Duration::from_millis(20), Duration::from_millis(50)).unwrap();
        let range = TimeRange::from_interval(interval, tolerance).unwrap();
        assert_eq!(range.min(), interval - tolerance.min());
        assert_eq!(range.max(), interval + tolerance.max());
    }

    #[test]
    fn time_range_from_interval_lower_too_large() {
        let interval = Duration::from_millis(100);
        let tolerance = TimeRange::from_range(Duration::from_millis(200), Duration::from_millis(300)).unwrap();
        assert_eq!(
            TimeRange::from_interval(interval, tolerance),
            Err(ErrorCode::InvalidArgument)
        );
    }

    #[test]
    fn time_range_from_interval_upper_overflows() {
        let tolerance = TimeRange::from_range(Duration::ZERO, Duration::MAX).unwrap();
        assert_eq!(
            TimeRange::from_interval(Duration::from_millis(1), tolerance),
            Err(ErrorCode::InvalidArgument)
        );
    }

    #[test]
    fn time_offset_valid() {
        let monitor_starting_point = Instant::now();
        MockClock::advance(Duration::from_millis(5));
        let hmon_starting_point = Instant::now();
        let result = time_offset::<u32>(hmon_starting_point, monitor_starting_point);
        assert_eq!(result, Some(5));
    }

    #[test]
    fn time_offset_wrong_order() {
        let hmon_starting_point = Instant::now();
        MockClock::advance(Duration::from_millis(1));
        let monitor_starting_point = Instant::now();
        let result = time_offset::<u32>(hmon_starting_point, monitor_starting_point);
        assert!(result.is_none());
    }

    #[test]
    #[should_panic(expected = "Duration is too big for the integer of this type")]
    fn time_offset_diff_too_large() {
        const HUNDRED_DAYS_AS_SECS: u64 = 100 * 24 * 60 * 60;
        let monitor_starting_point = Instant::now();
        MockClock::advance(Duration::from_secs(HUNDRED_DAYS_AS_SECS));
        let hmon_starting_point = Instant::now();
        let _ = time_offset::<u32>(hmon_starting_point, monitor_starting_point);
    }

    #[test]
    fn duration_to_int_valid() {
        let result: u32 = duration_to_int(Duration::from_millis(1234));
        assert_eq!(result, 1234);
    }

    #[test]
    #[should_panic(expected = "Duration is too big for the integer of this type")]
    fn duration_to_int_too_large() {
        const HUNDRED_DAYS_AS_SECS: u64 = 100 * 24 * 60 * 60;
        let _result: u32 = duration_to_int(Duration::from_secs(HUNDRED_DAYS_AS_SECS));
    }

    #[test]
    #[cfg_attr(miri, ignore)] // Miri cannot start a process.
    fn abort_on_internal_error_with_a_panicking_logger_aborts() {
        assert_aborts(
            "common::tests::abort_on_internal_error_with_a_panicking_logger_aborts",
            || {
                assert!(score_log::set_global_logger(Box::new(PanickingLogger)).is_ok());
                score_log::set_max_level(LevelFilter::Trace);
                abort_on_internal_error("internal error");
            },
        );
    }
}
