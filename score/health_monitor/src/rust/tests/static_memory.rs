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
//! The global allocator of this test binary counts allocations while armed.
//! The health monitor is built with the stub supervisor client, which logs each alive notification;
//! a logger that only counts records takes the place of the counting supervisor client of the C++ test.
//! The binary has no test harness, so no harness thread allocates while the test counts.

use core::alloc::{GlobalAlloc, Layout};
use core::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
use core::time::Duration;
use health_monitoring_lib::deadline::DeadlineMonitorBuilder;
use health_monitoring_lib::heartbeat::HeartbeatMonitorBuilder;
use health_monitoring_lib::logic::LogicMonitorBuilder;
use health_monitoring_lib::{DeadlineTag, HealthMonitorBuilder, MonitorTag, StateTag, TimeRange};
use score_log::{Level, LevelFilter, Log, Metadata, Record};
use std::alloc::System;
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

/// Logger that counts records and formats nothing, so it allocates nothing.
///
/// A warning of the stub supervisor client is an alive notification; any other warning or error is a failure.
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

const DEADLINE_MONITOR: MonitorTag = MonitorTag::new("deadline_monitor");
const HEARTBEAT_MONITOR: MonitorTag = MonitorTag::new("heartbeat_monitor");
const LOGIC_MONITOR: MonitorTag = MonitorTag::new("logic_monitor");
const DEADLINE: DeadlineTag = DeadlineTag::new("deadline");
const STATE_A: StateTag = StateTag::new("a");
const STATE_B: StateTag = StateTag::new("b");

fn ms(millis: u64) -> Duration {
    Duration::from_millis(millis)
}

// TODO: enable once test_properties is available.
// #[record_property("PartiallyVerifies", "comp_req__health_monitor__static_memory, comp_req__health_monitor__nonblocking_api")]
// #[record_property("TestType", "requirements-based")]
// #[record_property("DerivationTechnique", "requirements-analysis")]
// #[record_property("Description", "Check that no thread allocates after start returns, while the application reports heartbeats, deadline starts and stops and state transitions, and the worker evaluates and notifies alive.")]
fn no_allocation_after_start() {
    assert!(score_log::set_global_logger(Box::new(CountingLogger)).is_ok());
    score_log::set_max_level(LevelFilter::Warn);

    let mut health_monitor = HealthMonitorBuilder::new()
        .add_deadline_monitor(
            DEADLINE_MONITOR,
            DeadlineMonitorBuilder::new().add_deadline(DEADLINE, TimeRange::new(ms(0), ms(5000))),
        )
        .add_heartbeat_monitor(
            HEARTBEAT_MONITOR,
            HeartbeatMonitorBuilder::new(TimeRange::new(ms(10), ms(5000))),
        )
        .add_logic_monitor(
            LOGIC_MONITOR,
            LogicMonitorBuilder::new(STATE_A)
                .add_state(STATE_A, &[STATE_B])
                .add_state(STATE_B, &[STATE_A]),
        )
        .with_internal_processing_cycle(ms(5))
        .with_supervisor_api_cycle(ms(5))
        .build()
        .unwrap();

    let deadline_monitor = health_monitor.get_deadline_monitor(DEADLINE_MONITOR).unwrap();
    let heartbeat_monitor = health_monitor.get_heartbeat_monitor(HEARTBEAT_MONITOR).unwrap();
    let logic_monitor = health_monitor.get_logic_monitor(LOGIC_MONITOR).unwrap();
    let mut deadline = deadline_monitor.get_deadline(DEADLINE).unwrap();

    health_monitor.start().unwrap();

    let count = ScopedAllocationCount::start();
    // The worker thread sets the time of the first heartbeat cycle when it starts, so the heartbeats begin after its
    // first alive notification.
    let wait_end = Instant::now() + ms(1000);
    while NOTIFICATIONS.load(Ordering::Relaxed) == 0 && Instant::now() < wait_end {
        std::thread::sleep(ms(1));
    }
    assert!(NOTIFICATIONS.load(Ordering::Relaxed) > 0);

    let mut in_state_a = true;
    let end = Instant::now() + ms(300);
    let mut round = 0usize;
    while Instant::now() < end {
        // One heartbeat per 50 ms, the first about 25 ms after the first alive notification, so each is above the
        // 10 ms minimum and no internal processing cycle sees two.
        if round % 10 == 5 {
            heartbeat_monitor.heartbeat();
        }
        // The handle is a temporary, so the deadline stops at the end of the statement.
        assert!(deadline.start().is_ok());
        let target = if in_state_a { STATE_B } else { STATE_A };
        assert!(logic_monitor.transition(target).is_ok());
        in_state_a = !in_state_a;
        std::thread::sleep(ms(5));
        round += 1;
    }

    // The worker still notifies alive, so every monitor passed its evaluations.
    let notifications_before_last_round = NOTIFICATIONS.load(Ordering::Relaxed);
    let wait_end = Instant::now() + ms(1000);
    while NOTIFICATIONS.load(Ordering::Relaxed) <= notifications_before_last_round && Instant::now() < wait_end {
        std::thread::sleep(ms(1));
    }
    let notified_after_last_round = NOTIFICATIONS.load(Ordering::Relaxed) > notifications_before_last_round;
    let allocations = count.stop();

    assert!(notified_after_last_round);
    assert!(notifications_before_last_round > 10);
    assert_eq!(WARNINGS.load(Ordering::Relaxed), 0);
    assert_eq!(allocations, 0);
}

fn main() {
    no_allocation_after_start();
}
