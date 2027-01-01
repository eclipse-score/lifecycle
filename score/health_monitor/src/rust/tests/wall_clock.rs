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

//! Checks that jumps of the wall clock do not affect the time supervision.
//!
//! This test binary replaces `clock_gettime` of libc, so a test can move the wall clock without privileges.
//! The health monitor uses the stub supervisor client, which logs each alive notification.

#![cfg(target_os = "linux")]

use core::sync::atomic::{AtomicI64, AtomicUsize, Ordering};
use core::time::Duration;
use health_monitoring_lib::deadline::DeadlineMonitorBuilder;
use health_monitoring_lib::{HealthMonitorBuilder, TimeRange};
use score_log::{Level, LevelFilter, Log, Metadata, Record};
use std::time::Instant;

/// Offset of the wall clock in seconds.
static WALL_CLOCK_OFFSET: AtomicI64 = AtomicI64::new(0);

/// Replaces `clock_gettime` of libc in this test binary.
/// Adds `WALL_CLOCK_OFFSET` to `CLOCK_REALTIME`.
///
/// # Safety
///
/// `time` must be valid for writes.
#[no_mangle]
pub unsafe extern "C" fn clock_gettime(clock: libc::clockid_t, time: *mut libc::timespec) -> libc::c_int {
    // SAFETY: the caller passes a pointer that is valid for writes.
    let result = unsafe { libc::syscall(libc::SYS_clock_gettime, clock, time) } as libc::c_int;
    if result == 0 && clock == libc::CLOCK_REALTIME {
        // SAFETY: the system call succeeded, so `time` is valid and initialized.
        unsafe { (*time).tv_sec += WALL_CLOCK_OFFSET.load(Ordering::Relaxed) };
    }
    result
}

static NOTIFICATIONS: AtomicUsize = AtomicUsize::new(0);

/// Logger that counts the alive notifications of the stub supervisor client.
struct NotificationCounter;

impl Log for NotificationCounter {
    fn enabled(&self, metadata: &Metadata) -> bool {
        metadata.level() <= Level::Warn
    }

    fn context(&self) -> &str {
        "TEST"
    }

    fn log(&self, record: &Record) {
        if record.file().ends_with("stub_supervisor_api_client.rs") {
            NOTIFICATIONS.fetch_add(1, Ordering::Relaxed);
        }
    }

    fn flush(&self) {}
}

fn ms(millis: u64) -> Duration {
    Duration::from_millis(millis)
}

/// Waits up to 5 s for `count` more alive notifications.
fn wait_for_notifications(count: usize) -> bool {
    let target = NOTIFICATIONS.load(Ordering::Relaxed) + count;
    let wait_end = Instant::now() + ms(5000);
    while NOTIFICATIONS.load(Ordering::Relaxed) < target && Instant::now() < wait_end {
        std::thread::sleep(ms(1));
    }
    NOTIFICATIONS.load(Ordering::Relaxed) >= target
}

/// Reads the wall clock through std, to check the replacement of `clock_gettime`.
#[expect(clippy::disallowed_types, reason = "the test reads the wall clock on purpose")]
fn wall_clock_now() -> std::time::SystemTime {
    std::time::SystemTime::now()
}

#[test]
fn wall_clock_jumps_do_not_affect_the_supervision() {
    assert!(score_log::set_global_logger(Box::new(NotificationCounter)).is_ok());
    score_log::set_max_level(LevelFilter::Warn);

    let deadline_range = TimeRange::from_range(ms(0), ms(60_000)).unwrap();
    let mut health_monitor = HealthMonitorBuilder::new()
        .with_internal_processing_cycle(ms(5))
        .with_supervisor_api_cycle(ms(5))
        .add_deadline_monitor(
            "deadline_monitor",
            DeadlineMonitorBuilder::new().add_deadline("deadline", deadline_range),
        )
        .build()
        .unwrap();
    let deadline_monitor = health_monitor.get_deadline_monitor("deadline_monitor").unwrap();
    let mut deadline = deadline_monitor.get_deadline("deadline").unwrap();
    health_monitor.start().unwrap();
    let _handle = deadline.start().unwrap();
    assert!(wait_for_notifications(1));

    let before_jump = wall_clock_now();
    WALL_CLOCK_OFFSET.store(3600, Ordering::Relaxed);
    // The jump is visible to std, so the replacement of `clock_gettime` works.
    assert!(wall_clock_now().duration_since(before_jump).unwrap() >= Duration::from_secs(3500));
    // On the wall clock, the deadline is one hour old and its maximum is 60 s.
    assert!(wait_for_notifications(20));

    WALL_CLOCK_OFFSET.store(-3600, Ordering::Relaxed);
    assert!(wait_for_notifications(20));
}
