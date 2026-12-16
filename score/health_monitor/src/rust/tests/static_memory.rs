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

//! Checks that the health monitor does not allocate after `start` returns.
//!
//! The global allocator of this test binary counts allocations of every thread while `COUNTING` is set.
//! The health monitor uses the stub supervisor client, which logs each alive notification.
//! A logger that only counts records receives those logs.
//!
//! The test harness allocates while it starts a test and handles its result.
//! Run with `--test-threads=1`, so the harness waits for the result while a test counts.
//! Each test fails without it.
//!
//! The counting allocator does not see allocations through malloc from C or C++ code.

use core::alloc::{GlobalAlloc, Layout};
use core::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
use core::time::Duration;
use health_monitoring_lib::deadline::DeadlineMonitorBuilder;
use health_monitoring_lib::heartbeat::HeartbeatMonitorBuilder;
use health_monitoring_lib::logic::LogicMonitorBuilder;
use health_monitoring_lib::{DeadlineTag, HealthMonitor, HealthMonitorBuilder, MonitorTag, StateTag, TimeRange};
use score_log::{Level, LevelFilter, Log, Metadata, Record};
use std::alloc::System;
use std::sync::Once;
use std::time::Instant;

static COUNTING: AtomicBool = AtomicBool::new(false);
static ALLOCATIONS: AtomicUsize = AtomicUsize::new(0);

/// System allocator that counts allocations while `COUNTING` is set.
struct CountingAllocator;

impl CountingAllocator {
    fn count() {
        if COUNTING.load(Ordering::Relaxed) {
            ALLOCATIONS.fetch_add(1, Ordering::Relaxed);
        }
    }
}

// SAFETY: every call is forwarded to the system allocator with the same arguments.
unsafe impl GlobalAlloc for CountingAllocator {
    unsafe fn alloc(&self, layout: Layout) -> *mut u8 {
        Self::count();
        // SAFETY: the caller upholds the contract of `GlobalAlloc::alloc`.
        unsafe { System.alloc(layout) }
    }

    unsafe fn alloc_zeroed(&self, layout: Layout) -> *mut u8 {
        Self::count();
        // SAFETY: the caller upholds the contract of `GlobalAlloc::alloc_zeroed`.
        unsafe { System.alloc_zeroed(layout) }
    }

    unsafe fn realloc(&self, ptr: *mut u8, layout: Layout, new_size: usize) -> *mut u8 {
        Self::count();
        // SAFETY: the caller upholds the contract of `GlobalAlloc::realloc`.
        unsafe { System.realloc(ptr, layout, new_size) }
    }

    unsafe fn dealloc(&self, ptr: *mut u8, layout: Layout) {
        // SAFETY: the caller upholds the contract of `GlobalAlloc::dealloc`.
        unsafe { System.dealloc(ptr, layout) }
    }
}

#[global_allocator]
static ALLOCATOR: CountingAllocator = CountingAllocator;

static NOTIFICATIONS: AtomicUsize = AtomicUsize::new(0);
static WARNINGS: AtomicUsize = AtomicUsize::new(0);
static FAILED_CYCLES: AtomicUsize = AtomicUsize::new(0);

/// Logger that counts records and formats nothing, so it allocates nothing.
///
/// A warning of the stub supervisor client is an alive notification.
/// A warning of the worker is a cycle with at least one failed monitor.
/// Any other warning or error is a failure.
struct CountingLogger;

impl Log for CountingLogger {
    fn enabled(&self, metadata: &Metadata) -> bool {
        metadata.level() <= Level::Warn
    }

    fn context(&self) -> &str {
        "TEST"
    }

    fn log(&self, record: &Record) {
        if record.level() > Level::Warn {
            return;
        }
        if record.file().ends_with("stub_supervisor_api_client.rs") {
            NOTIFICATIONS.fetch_add(1, Ordering::Relaxed);
        } else if record.file().ends_with("worker.rs") {
            FAILED_CYCLES.fetch_add(1, Ordering::Relaxed);
        } else {
            WARNINGS.fetch_add(1, Ordering::Relaxed);
        }
    }

    fn flush(&self) {}
}

/// Stops counting allocations when dropped, so a failed assertion does not leave counting on.
struct ScopedAllocationCount;

impl ScopedAllocationCount {
    fn start() -> Self {
        ALLOCATIONS.store(0, Ordering::Relaxed);
        COUNTING.store(true, Ordering::Relaxed);
        Self
    }

    fn stop(self) -> usize {
        COUNTING.store(false, Ordering::Relaxed);
        ALLOCATIONS.load(Ordering::Relaxed)
    }
}

impl Drop for ScopedAllocationCount {
    fn drop(&mut self) {
        COUNTING.store(false, Ordering::Relaxed);
    }
}

static LOGGER: Once = Once::new();

/// Checks if the harness runs one test at a time, as `--test-threads` or `RUST_TEST_THREADS` sets it.
fn runs_one_test_at_a_time() -> bool {
    let args: Vec<String> = std::env::args().collect();
    let threads_arg = args.iter().enumerate().find_map(|(index, arg)| {
        if arg == "--test-threads" {
            args.get(index + 1).cloned()
        } else {
            arg.strip_prefix("--test-threads=").map(str::to_owned)
        }
    });
    threads_arg
        .or_else(|| std::env::var("RUST_TEST_THREADS").ok())
        .as_deref()
        == Some("1")
}

/// Fails unless the harness runs one test at a time, then sets the logger once and resets the record counts.
fn setup() {
    assert!(
        runs_one_test_at_a_time(),
        "run with --test-threads=1, because the harness allocates while it runs another test"
    );
    LOGGER.call_once(|| {
        assert!(score_log::set_global_logger(Box::new(CountingLogger)).is_ok());
        score_log::set_max_level(LevelFilter::Warn);
    });
    NOTIFICATIONS.store(0, Ordering::Relaxed);
    WARNINGS.store(0, Ordering::Relaxed);
    FAILED_CYCLES.store(0, Ordering::Relaxed);
    // The harness allocates when it first waits for a test result.
    // The sleep lets that wait start before the test counts.
    std::thread::sleep(ms(100));
}

fn ms(millis: u64) -> Duration {
    Duration::from_millis(millis)
}

fn wait_for_notification_after(notifications: usize) -> bool {
    let wait_end = Instant::now() + ms(1000);
    while NOTIFICATIONS.load(Ordering::Relaxed) <= notifications && Instant::now() < wait_end {
        std::thread::sleep(ms(1));
    }
    NOTIFICATIONS.load(Ordering::Relaxed) > notifications
}

/// Waits up to 1 s for the first cycle with a failed monitor.
fn wait_for_failed_cycle() -> bool {
    let wait_end = Instant::now() + ms(1000);
    while FAILED_CYCLES.load(Ordering::Relaxed) == 0 && Instant::now() < wait_end {
        std::thread::sleep(ms(1));
    }
    FAILED_CYCLES.load(Ordering::Relaxed) > 0
}

/// Starts the health monitor and checks that no thread allocates until the alive notification after the last report.
///
/// `report` gets the round number and runs every 5 ms for 300 ms.
/// The first round starts after the first alive notification.
fn assert_no_allocation_after_start(mut health_monitor: HealthMonitor, mut report: impl FnMut(usize)) {
    health_monitor.start().unwrap();

    let count = ScopedAllocationCount::start();
    // The worker sets the first heartbeat cycle time on start, so heartbeats begin after its first alive notification.
    assert!(wait_for_notification_after(0));

    let end = Instant::now() + ms(300);
    let mut round = 0usize;
    while Instant::now() < end {
        report(round);
        std::thread::sleep(ms(5));
        round += 1;
    }

    // The worker still notifies alive, so every monitor passed its evaluations.
    let notifications_before_last_round = NOTIFICATIONS.load(Ordering::Relaxed);
    let notified_after_last_round = wait_for_notification_after(notifications_before_last_round);
    let allocations = count.stop();

    assert!(notified_after_last_round);
    assert!(notifications_before_last_round > 10);
    assert_eq!(WARNINGS.load(Ordering::Relaxed), 0);
    assert_eq!(FAILED_CYCLES.load(Ordering::Relaxed), 0);
    assert_eq!(allocations, 0);
}

fn builder() -> HealthMonitorBuilder {
    HealthMonitorBuilder::new()
        .with_internal_processing_cycle(ms(5))
        .with_supervisor_api_cycle(ms(5))
}

// Building an owned tag allocates, so every test builds its tags before counting starts.

#[test]
fn heartbeat_does_not_allocate() {
    setup();
    let monitor_tag = MonitorTag::new("heartbeat monitor with a long tag");

    let mut health_monitor = builder()
        .add_heartbeat_monitor(
            &monitor_tag,
            HeartbeatMonitorBuilder::new(TimeRange::from_range(ms(10), ms(5000)).unwrap()),
        )
        .build()
        .unwrap();
    let heartbeat_monitor = health_monitor.get_heartbeat_monitor(&monitor_tag).unwrap();

    assert_no_allocation_after_start(health_monitor, |round| {
        // The application sends a heartbeat every 50 ms, which is above the 10 ms minimum.
        // No internal processing cycle sees two heartbeats.
        if round % 10 == 5 {
            heartbeat_monitor.heartbeat();
        }
    });
}

#[test]
fn deadline_start_and_stop_do_not_allocate() {
    setup();
    let monitor_tag = MonitorTag::new("deadline monitor with a long tag");
    let deadline_tag = DeadlineTag::new("deadline with a long tag");

    let mut health_monitor = builder()
        .add_deadline_monitor(
            &monitor_tag,
            DeadlineMonitorBuilder::new().add_deadline(&deadline_tag, TimeRange::from_range(ms(0), ms(5000)).unwrap()),
        )
        .build()
        .unwrap();
    let deadline_monitor = health_monitor.get_deadline_monitor(&monitor_tag).unwrap();
    let mut deadline = deadline_monitor.get_deadline(&deadline_tag).unwrap();

    assert_no_allocation_after_start(health_monitor, |_| {
        // The handle is a temporary, so the deadline stops at the end of the statement.
        assert!(deadline.start().is_ok());
    });
}

#[test]
fn logic_transition_and_state_do_not_allocate() {
    setup();
    let monitor_tag = MonitorTag::new("logic monitor with a long tag");
    let state_a = StateTag::new("first state with a long tag");
    let state_b = StateTag::new("second state with a long tag");

    let mut health_monitor = builder()
        .add_logic_monitor(
            &monitor_tag,
            LogicMonitorBuilder::new(&state_a)
                .add_state(&state_a, &[state_b.view()])
                .add_state(&state_b, &[state_a.view()]),
        )
        .build()
        .unwrap();
    let logic_monitor = health_monitor.get_logic_monitor(&monitor_tag).unwrap();

    assert_no_allocation_after_start(health_monitor, |round| {
        let target = if round % 2 == 0 { &state_b } else { &state_a };
        assert!(logic_monitor.transition(target).is_ok());
        assert_eq!(logic_monitor.state().unwrap(), target.view());
    });
}

#[test]
fn worker_evaluation_does_not_allocate() {
    setup();
    let deadline_monitor_tag = MonitorTag::new("deadline monitor with a long tag");
    let heartbeat_monitor_tag = MonitorTag::new("heartbeat monitor with a long tag");
    let logic_monitor_tag = MonitorTag::new("logic monitor with a long tag");
    let deadline_tag = DeadlineTag::new("deadline with a long tag");
    let state_a = StateTag::new("first state with a long tag");
    let state_b = StateTag::new("second state with a long tag");

    // The heartbeat range ends after the test, so the heartbeat monitor passes without heartbeats.
    let mut health_monitor = builder()
        .add_deadline_monitor(
            &deadline_monitor_tag,
            DeadlineMonitorBuilder::new().add_deadline(&deadline_tag, TimeRange::from_range(ms(0), ms(5000)).unwrap()),
        )
        .add_heartbeat_monitor(
            &heartbeat_monitor_tag,
            HeartbeatMonitorBuilder::new(TimeRange::from_range(ms(10), ms(5000)).unwrap()),
        )
        .add_logic_monitor(
            &logic_monitor_tag,
            LogicMonitorBuilder::new(&state_a)
                .add_state(&state_a, &[state_b.view()])
                .add_state(&state_b, &[state_a.view()]),
        )
        .build()
        .unwrap();
    let _deadline_monitor = health_monitor.get_deadline_monitor(&deadline_monitor_tag).unwrap();
    let _heartbeat_monitor = health_monitor.get_heartbeat_monitor(&heartbeat_monitor_tag).unwrap();
    let _logic_monitor = health_monitor.get_logic_monitor(&logic_monitor_tag).unwrap();

    assert_no_allocation_after_start(health_monitor, |_| {});
}

#[test]
fn failed_evaluation_does_not_allocate() {
    setup();
    let deadline_monitor_tag = MonitorTag::new("deadline monitor with a long tag");
    let heartbeat_monitor_tag = MonitorTag::new("heartbeat monitor with a long tag");
    let logic_monitor_tag = MonitorTag::new("logic monitor with a long tag");
    let deadline_tag = DeadlineTag::new("deadline with a long tag");
    let state_a = StateTag::new("first state with a long tag");
    let state_b = StateTag::new("second state with a long tag");
    // The ranges start after the test, so a stop and a heartbeat are too early.
    let range = TimeRange::from_range(ms(60_000), ms(120_000)).unwrap();

    let mut health_monitor = HealthMonitorBuilder::new()
        .with_internal_processing_cycle(ms(200))
        .with_supervisor_api_cycle(ms(200))
        .add_deadline_monitor(
            &deadline_monitor_tag,
            DeadlineMonitorBuilder::new().add_deadline(&deadline_tag, range),
        )
        .add_heartbeat_monitor(&heartbeat_monitor_tag, HeartbeatMonitorBuilder::new(range))
        .add_logic_monitor(
            &logic_monitor_tag,
            LogicMonitorBuilder::new(&state_a)
                .add_state(&state_a, &[state_b.view()])
                .add_state(&state_b, &[state_a.view()]),
        )
        .build()
        .unwrap();
    let deadline_monitor = health_monitor.get_deadline_monitor(&deadline_monitor_tag).unwrap();
    let mut deadline = deadline_monitor.get_deadline(&deadline_tag).unwrap();
    let heartbeat_monitor = health_monitor.get_heartbeat_monitor(&heartbeat_monitor_tag).unwrap();
    let logic_monitor = health_monitor.get_logic_monitor(&logic_monitor_tag).unwrap();
    health_monitor.start().unwrap();

    let count = ScopedAllocationCount::start();
    // A full cycle follows the notification, so one evaluation sees all three reports.
    let notified = wait_for_notification_after(0);
    let stopped = deadline.start().map(|handle| handle.stop());
    heartbeat_monitor.heartbeat();
    let transition = logic_monitor.transition(&state_a);
    // The reports can log too, so only later warnings belong to the evaluation.
    let warnings_of_reports = WARNINGS.load(Ordering::Relaxed);
    let failed = wait_for_failed_cycle();
    // The worker thread ends after the failed cycle.
    std::thread::sleep(ms(100));
    let allocations = count.stop();

    assert!(notified);
    assert!(stopped.is_ok());
    assert!(transition.is_err());
    assert!(failed);
    // One warning per monitor kind shows that the cycle found all three failures.
    assert_eq!(WARNINGS.load(Ordering::Relaxed) - warnings_of_reports, 3);
    assert_eq!(allocations, 0);
}
