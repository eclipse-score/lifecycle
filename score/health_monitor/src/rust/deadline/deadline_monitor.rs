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
use crate::common::{duration_to_int, is_whole_millis, Monitor, MonitorEvalHandle, MonitorEvaluator, TimeRange};
use crate::deadline::common::{DeadlineTemplate, StateIndex};
use crate::deadline::deadline_state::{DeadlineState, DeadlineStateSnapshot};
use crate::health_monitor::HealthMonitorError;
use crate::log::{error, warn, ScoreDebug};
use crate::protected_memory::ProtectedMemoryAllocator;
use crate::tag::{DeadlineTag, MonitorTag};
use core::hash::Hash;
use core::time::Duration;
use std::collections::HashMap;
use std::sync::Arc;
use std::time::Instant;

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
    /// A tag added twice makes the health monitor build fail.
    /// So does a range that is not whole milliseconds or has a maximum above `u32::MAX` milliseconds.
    pub fn add_deadline(mut self, deadline_tag: DeadlineTag, range: TimeRange) -> Self {
        self.add_deadline_internal(deadline_tag, range);
        self
    }

    /// Builds the DeadlineMonitor with the configured deadlines.
    ///
    /// Fails with [`HealthMonitorError::InvalidArgument`] if there is no deadline or a deadline tag repeats.
    /// It also fails if a range is not whole milliseconds or its maximum is above `u32::MAX` milliseconds.
    pub(crate) fn build(
        self,
        monitor_tag: MonitorTag,
        _allocator: &ProtectedMemoryAllocator,
    ) -> Result<DeadlineMonitor, HealthMonitorError> {
        if self.deadlines.is_empty() {
            error!(
                "Deadline monitor {:?} No deadlines have been added. DeadlineMonitor cannot be created.",
                monitor_tag
            );
            return Err(HealthMonitorError::InvalidArgument);
        }

        // Each deadline is taken by its tag, so a repeated tag would leave a deadline that no one can take.
        for (index, (deadline_tag, _)) in self.deadlines.iter().enumerate() {
            if self.deadlines[..index].iter().any(|(tag, _)| tag == deadline_tag) {
                error!(
                    "Deadline monitor {:?} Deadline {:?} is defined more than once.",
                    monitor_tag, deadline_tag
                );
                return Err(HealthMonitorError::InvalidArgument);
            }
        }

        // The expected end, start plus range maximum, is held in 32 bits.
        let largest_range = Duration::from_millis(u64::from(u32::MAX));
        for (deadline_tag, range) in self.deadlines.iter() {
            // `as_millis()` at start and stop would truncate parts of a millisecond.
            if !is_whole_millis(range.min) || !is_whole_millis(range.max) {
                error!(
                    "Deadline monitor {:?} Deadline {:?} range {:?} to {:?} must be whole milliseconds.",
                    monitor_tag, deadline_tag, range.min, range.max
                );
                return Err(HealthMonitorError::InvalidArgument);
            }
            if range.max > largest_range {
                error!(
                    "Deadline monitor {:?} Deadline {:?} range maximum {:?} must be at most {:?}",
                    monitor_tag, deadline_tag, range.max, largest_range
                );
                return Err(HealthMonitorError::InvalidArgument);
            }
        }

        let inner = Arc::new(DeadlineMonitorInner::new(monitor_tag, self.deadlines));
        Ok(DeadlineMonitor::new(inner))
    }

    // Used by FFI and config parsing code which prefer not to move builder instance

    pub(super) fn add_deadline_internal(&mut self, deadline_tag: DeadlineTag, range: TimeRange) {
        self.deadlines.push((deadline_tag, range));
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
    ///  - Err(HealthMonitorError::AlreadyTaken) - if the deadline is already in use
    ///  - Err(HealthMonitorError::UnknownTag) - if the deadline tag is not registered
    pub fn get_deadline(&self, deadline_tag: DeadlineTag) -> Result<Deadline, HealthMonitorError> {
        self.inner.get_deadline(deadline_tag)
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
    deadline_tag: DeadlineTag,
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
    ///
    /// Starts the deadline - it will be monitored by health monitoring system.
    ///
    /// # Returns
    ///  - Ok(DeadlineHandle) - if the deadline was started successfully.
    ///  - Err(HealthMonitorError::DeadlineFailed) - if the deadline was already missed before
    ///
    pub fn start(&mut self) -> Result<DeadlineHandle<'_>, HealthMonitorError> {
        // SAFETY: We ensure that the caller upholds the safety contract for FFI usage by using &'a mut self lifetime in DeadlineHandle
        unsafe { self.start_internal().map(|_| DeadlineHandle(self)) }
    }

    /// Starts the deadline - it will be monitored by health monitoring system.
    /// This function is for FFI usage only!
    ///
    /// # Safety
    ///
    /// Caller must ensure that deadline is not used until it's stopped.
    /// After this call You shall assure there's only a single owner of the `Deadline` instance and it does not call start before stopping.
    pub(super) unsafe fn start_internal(&mut self) -> Result<(), HealthMonitorError> {
        let now = duration_to_int::<u32>(self.monitor.monitor_starting_point.elapsed());
        let max_time = now + self.range.max.as_millis() as u32;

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
            warn!("Trying to start deadline {:?} that already failed", self.deadline_tag);
            Err(HealthMonitorError::DeadlineFailed)
        } else {
            Ok(())
        }
    }

    pub(super) fn stop_internal(&mut self) {
        let now = duration_to_int::<u32>(self.monitor.monitor_starting_point.elapsed());
        let max = self.range.max.as_millis() as u32;
        let min = self.range.min.as_millis() as u32;

        let mut possible_err = (None, 0);

        let _ = self.monitor.active_deadlines[*self.state_index]
            .1
            .update(|mut current| {
                debug_assert!(
                    current.is_running(),
                    "Deadline({:?}) is not running when trying to stop",
                    self.deadline_tag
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
                error!("Deadline {:?} stopped too early by {} ms", self.deadline_tag, val);
            },
            (Some(DeadlineEvaluationError::TooLate), val) => {
                error!("Deadline {:?} stopped too late by {} ms", self.deadline_tag, val);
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
            .field("tag", &self.deadline_tag)
            .field("state_index", &self.state_index)
            .finish()
    }
}

impl Drop for Deadline {
    fn drop(&mut self) {
        self.monitor.release_deadline(self.deadline_tag);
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
        let now = duration_to_int::<u32>(self.monitor_starting_point.elapsed());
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
                active_deadlines.push((deadline_tag, DeadlineState::new()));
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

    fn release_deadline(&self, deadline_tag: DeadlineTag) {
        if let Some(template) = self.deadlines.get(&deadline_tag) {
            template.release_deadline();
        } else {
            unreachable!("Releasing unknown deadline tag: {:?}", deadline_tag);
        }
    }

    pub(crate) fn get_deadline(self: &Arc<Self>, deadline_tag: DeadlineTag) -> Result<Deadline, HealthMonitorError> {
        if let Some(template) = self.deadlines.get(&deadline_tag) {
            match template.acquire_deadline() {
                Some(range) => Ok(Deadline {
                    range,
                    deadline_tag,
                    monitor: self.clone(),
                    state_index: template.assigned_state_index,
                }),
                None => Err(HealthMonitorError::AlreadyTaken),
            }
        } else {
            Err(HealthMonitorError::UnknownTag)
        }
    }
}

#[score_testing_macros::test_mod_with_log]
#[cfg(all(test, not(loom)))]
mod tests {
    use super::*;

    fn create_monitor_with_deadlines() -> DeadlineMonitor {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::from("deadline_monitor");
        DeadlineMonitorBuilder::new()
            .add_deadline(
                DeadlineTag::from("deadline_long"),
                TimeRange::new(core::time::Duration::from_secs(1), core::time::Duration::from_secs(50)),
            )
            .add_deadline(
                DeadlineTag::from("deadline_fast"),
                TimeRange::new(
                    core::time::Duration::from_millis(0),
                    core::time::Duration::from_millis(50),
                ),
            )
            .build(monitor_tag, &allocator)
            .unwrap()
    }

    fn create_monitor_with_multiple_running_deadlines() -> DeadlineMonitor {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::from("deadline_monitor");
        DeadlineMonitorBuilder::new()
            .add_deadline(
                DeadlineTag::from("slow"),
                TimeRange::new(core::time::Duration::from_secs(0), core::time::Duration::from_secs(50)),
            )
            .add_deadline(
                DeadlineTag::from("deadline_fast1"),
                TimeRange::new(
                    core::time::Duration::from_millis(0),
                    core::time::Duration::from_millis(50),
                ),
            )
            .add_deadline(
                DeadlineTag::from("deadline_fast2"),
                TimeRange::new(
                    core::time::Duration::from_millis(0),
                    core::time::Duration::from_millis(34),
                ),
            )
            .add_deadline(
                DeadlineTag::from("deadline_fast3"),
                TimeRange::new(
                    core::time::Duration::from_millis(0),
                    core::time::Duration::from_millis(10),
                ),
            )
            .build(monitor_tag, &allocator)
            .unwrap()
    }

    fn build_with_deadlines(deadlines: &[(&'static str, TimeRange)]) -> Result<DeadlineMonitor, HealthMonitorError> {
        let allocator = ProtectedMemoryAllocator {};
        let mut builder = DeadlineMonitorBuilder::new();
        for (tag, range) in deadlines {
            builder = builder.add_deadline(DeadlineTag::from(*tag), *range);
        }
        builder.build(MonitorTag::from("deadline_monitor"), &allocator)
    }

    fn range_ms(min: u64, max: u64) -> TimeRange {
        TimeRange::new(Duration::from_millis(min), Duration::from_millis(max))
    }

    /// Largest range maximum in milliseconds, as the expected end of a deadline has 32 bits.
    const LARGEST_32_BIT_MS: u64 = u32::MAX as u64;

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__dl_cfg")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that an empty deadline list fails with InvalidArgument.")]
    #[test]
    fn deadline_build_without_deadlines() {
        assert_eq!(
            build_with_deadlines(&[]).err(),
            Some(HealthMonitorError::InvalidArgument)
        );
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__deadline_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that two deadlines with one tag fail with InvalidArgument, with different and with equal ranges.")]
    #[test]
    fn deadline_build_repeated_tag() {
        let different_ranges = [("a", range_ms(1, 2)), ("b", range_ms(1, 2)), ("a", range_ms(5, 9))];
        assert_eq!(
            build_with_deadlines(&different_ranges).err(),
            Some(HealthMonitorError::InvalidArgument)
        );
        let equal_ranges = [("a", range_ms(1, 2)), ("a", range_ms(1, 2))];
        assert_eq!(
            build_with_deadlines(&equal_ranges).err(),
            Some(HealthMonitorError::InvalidArgument)
        );
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__fail_silent")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a range maximum of 2^32 - 1 ms is accepted.")]
    #[test]
    fn deadline_build_range_max_of_32_bits() {
        assert!(build_with_deadlines(&[("a", range_ms(0, LARGEST_32_BIT_MS))]).is_ok());
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__fail_silent")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a range maximum of 2^32 ms fails with InvalidArgument, also after a valid deadline.")]
    #[test]
    fn deadline_build_range_max_above_32_bits() {
        let first = [("a", range_ms(0, LARGEST_32_BIT_MS + 1))];
        assert_eq!(
            build_with_deadlines(&first).err(),
            Some(HealthMonitorError::InvalidArgument)
        );
        let later = [("a", range_ms(80, 120)), ("b", range_ms(0, LARGEST_32_BIT_MS + 1))];
        assert_eq!(
            build_with_deadlines(&later).err(),
            Some(HealthMonitorError::InvalidArgument)
        );
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_sub_ms")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a range minimum or maximum that is not a whole number of milliseconds fails with InvalidArgument.")]
    #[test]
    fn deadline_build_sub_millisecond_range() {
        let min_with_fraction = TimeRange::new(Duration::from_micros(500), Duration::from_millis(2));
        assert_eq!(
            build_with_deadlines(&[("a", min_with_fraction)]).err(),
            Some(HealthMonitorError::InvalidArgument)
        );
        let max_with_fraction = TimeRange::new(Duration::from_millis(1), Duration::from_micros(1_500));
        assert_eq!(
            build_with_deadlines(&[("a", max_with_fraction)]).err(),
            Some(HealthMonitorError::InvalidArgument)
        );
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__deadline_exclusive")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that getting a deadline with an unconfigured tag fails with UnknownTag.")]
    #[test]
    fn get_deadline_unknown_tag() {
        let monitor = create_monitor_with_deadlines();
        let result = monitor.get_deadline(DeadlineTag::from("unknown"));
        assert_eq!(result.err(), Some(HealthMonitorError::UnknownTag));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__deadline_exclusive")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that a second get of a taken deadline fails with AlreadyTaken until the first one is dropped.")]
    #[test]
    fn get_deadline_twice_fails_until_released() {
        let monitor = create_monitor_with_deadlines();
        let deadline = monitor.get_deadline(DeadlineTag::from("deadline_long")).unwrap();

        let result = monitor.get_deadline(DeadlineTag::from("deadline_long"));
        assert_eq!(result.err(), Some(HealthMonitorError::AlreadyTaken));

        drop(deadline);
        assert!(monitor.get_deadline(DeadlineTag::from("deadline_long")).is_ok());
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__time_range_bounds")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a stop 1001 ms after the start of a deadline of 1 s to 50 s passes.")]
    #[test]
    fn start_stop_deadline_within_range_works() {
        let monitor = create_monitor_with_deadlines();
        let hmon_starting_point = Instant::now();
        let mut deadline = monitor.get_deadline(DeadlineTag::from("deadline_long")).unwrap();
        let handle = deadline.start().unwrap();

        std::thread::sleep(core::time::Duration::from_millis(1001)); // Sleep to simulate work within the deadline range

        drop(handle); // stop the deadline

        assert!(monitor.inner.evaluate(hmon_starting_point));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__dl_too_early, comp_req__health_monitor__detect_latency")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that the evaluation fails for a stop immediately after the start of a deadline with a minimum of 1 s.")]
    #[test]
    fn start_stop_deadline_outside_ranges_is_error_when_dropped_before_evaluate() {
        let monitor = create_monitor_with_deadlines();
        let hmon_starting_point = Instant::now();
        let mut deadline = monitor.get_deadline(DeadlineTag::from("deadline_long")).unwrap();
        let handle = deadline.start().unwrap();

        drop(handle); // stop the deadline

        assert!(!monitor.inner.evaluate(hmon_starting_point));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__dl_too_early, comp_req__health_monitor__detect_latency")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that evaluate returns true while the deadline runs inside its range and false after an early stop.")]
    #[test]
    fn early_stop_after_an_evaluation_inside_the_range_fails() {
        let monitor = create_monitor_with_deadlines();
        let hmon_starting_point = Instant::now();
        let mut deadline = monitor.get_deadline(DeadlineTag::from("deadline_long")).unwrap();
        let handle = deadline.start().unwrap();

        // The running deadline is inside its range, so this evaluation passes.
        assert!(monitor.inner.evaluate(hmon_starting_point));

        drop(handle); // stop the deadline too early

        // The early stop is reported by the next evaluation.
        assert!(!monitor.inner.evaluate(hmon_starting_point));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__dl_failed_reuse, comp_req__health_monitor__failure_latch")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that a deadline that stopped too early refuses a new start with DeadlineFailed and the evaluation fails.")]
    #[test]
    fn deadline_failed_on_first_run_and_then_restarted_is_evaluated_as_error() {
        let monitor = create_monitor_with_deadlines();
        let hmon_starting_point = Instant::now();
        let mut deadline = monitor.get_deadline(DeadlineTag::from("deadline_long")).unwrap();
        let handle = deadline.start().unwrap();

        // So deadline failed, then we start it again so it shall be already expired and also evaluation shall work
        drop(handle); // stop the deadline
        drop(deadline); // drop the deadline to release it
        let mut deadline = monitor.get_deadline(DeadlineTag::from("deadline_long")).unwrap();
        let handle = deadline.start();
        assert_eq!(handle.err(), Some(HealthMonitorError::DeadlineFailed));

        assert!(!monitor.inner.evaluate(hmon_starting_point));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__time_range_bounds")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a stop in the start millisecond passes for a range minimum of 0 ms.")]
    #[test]
    fn stop_at_the_start_passes_for_a_zero_minimum() {
        let monitor = create_monitor_with_deadlines();
        let hmon_starting_point = Instant::now();
        let mut deadline = monitor.get_deadline(DeadlineTag::from("deadline_fast")).unwrap();
        let handle = deadline.start().unwrap();

        drop(handle); // stop the deadline, inside its range of 0 to 50 ms

        assert!(monitor.inner.evaluate(hmon_starting_point));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__dl_no_stop")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that three started deadlines that all passed their maximum fail the evaluation.")]
    #[test]
    fn monitor_with_multiple_running_deadlines() {
        let monitor = create_monitor_with_multiple_running_deadlines();
        let hmon_starting_point = Instant::now();

        let mut deadline = monitor.get_deadline(DeadlineTag::from("deadline_fast1")).unwrap();
        let _handle1 = deadline.start().unwrap();

        let mut deadline = monitor.get_deadline(DeadlineTag::from("deadline_fast2")).unwrap();
        let _handle2 = deadline.start().unwrap();

        let mut deadline = monitor.get_deadline(DeadlineTag::from("deadline_fast3")).unwrap();
        let _handle3 = deadline.start().unwrap();

        std::thread::sleep(core::time::Duration::from_millis(51)); // Sleep until all three deadlines missed their maximum

        assert!(!monitor.inner.evaluate(hmon_starting_point));
    }
}
