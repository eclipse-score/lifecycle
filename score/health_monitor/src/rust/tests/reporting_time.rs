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

//! Checks that the time of a report depends only on the configuration of its own monitor.
//!
//! Each test measures the longest of 500 000 reports three times, each time on a monitor with the same configuration:
//! - baseline: the monitor is the only one in its health monitor, and that health monitor is not started.
//! - aged: the baseline monitor after one million reports.
//! - crowded: the monitor and 300 monitors of each kind are in a started health monitor with 5 ms cycles.
//!
//! The longest aged and the longest crowded report must stay below three times the longest baseline report.
//! The tests show this independence, not a worst-case execution time.
//!
//! Run with `--test-threads=1`, so that no other test runs during a measurement.

use core::sync::atomic::{AtomicUsize, Ordering};
use core::time::Duration;
use health_monitoring_lib::deadline::{Deadline, DeadlineMonitor, DeadlineMonitorBuilder};
use health_monitoring_lib::heartbeat::{HeartbeatMonitor, HeartbeatMonitorBuilder};
use health_monitoring_lib::logic::{LogicMonitor, LogicMonitorBuilder};
use health_monitoring_lib::{DeadlineTag, HealthMonitor, HealthMonitorBuilder, MonitorTag, StateTag, TimeRange};
use score_log::{Level, LevelFilter, Log, Metadata, Record};
use std::sync::Once;
use std::time::Instant;

const OTHER_MONITORS_PER_KIND: usize = 300;

static NOTIFICATIONS: AtomicUsize = AtomicUsize::new(0);

/// Logger that counts the alive notifications of the stub supervisor client and drops every record.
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

/// Fails unless the harness runs one test at a time, then sets the logger once.
fn setup() {
    assert!(
        runs_one_test_at_a_time(),
        "run with --test-threads=1, because another test changes the measured times"
    );
    LOGGER.call_once(|| {
        assert!(score_log::set_global_logger(Box::new(NotificationCounter)).is_ok());
        score_log::set_max_level(LevelFilter::Warn);
    });
}

fn ms(millis: u64) -> Duration {
    Duration::from_millis(millis)
}

fn builder() -> HealthMonitorBuilder {
    HealthMonitorBuilder::new()
        .with_internal_processing_cycle(ms(5))
        .with_supervisor_api_cycle(ms(5))
}

fn wait_for_notification_after(notifications: usize) -> bool {
    let wait_end = Instant::now() + ms(1000);
    while NOTIFICATIONS.load(Ordering::Relaxed) <= notifications && Instant::now() < wait_end {
        std::thread::sleep(ms(1));
    }
    NOTIFICATIONS.load(Ordering::Relaxed) > notifications
}

/// Returns the time of the longest of `MEASURED_CALLS` `report` calls.
///
/// The function runs warm-up calls first and does not time them, because the first call would set the maximum.
/// The measured calls span several 5 ms cycles, so some of them overlap an evaluation of the worker.
fn longest_call(mut report: impl FnMut()) -> Duration {
    const WARM_UP_CALLS: u32 = 10_000;
    const MEASURED_CALLS: u32 = 500_000;
    for _ in 0..WARM_UP_CALLS {
        report();
    }
    (0..MEASURED_CALLS)
        .map(|_| {
            let start = Instant::now();
            report();
            start.elapsed()
        })
        .max()
        .unwrap()
}

fn other_tag(kind: &str, index: usize) -> MonitorTag {
    MonitorTag::new(format!("other {kind} monitor {index}").as_str())
}

/// Adds `OTHER_MONITORS_PER_KIND` monitors of each kind that pass every evaluation of a test and log nothing.
fn add_other_monitors(mut builder: HealthMonitorBuilder) -> HealthMonitorBuilder {
    let deadline_tag = DeadlineTag::new("other deadline");
    let state_a = StateTag::new("other first state");
    let state_b = StateTag::new("other second state");
    for index in 0..OTHER_MONITORS_PER_KIND {
        // The deadline never starts.
        builder = builder.add_deadline_monitor(
            &other_tag("deadline", index),
            DeadlineMonitorBuilder::new().add_deadline(&deadline_tag, TimeRange::new(ms(0), ms(5000))),
        );
        // The minimum is above half the 5 ms cycle, as the builder requires.
        // The range ends after the test, so the monitor passes without heartbeats.
        builder = builder.add_heartbeat_monitor(
            &other_tag("heartbeat", index),
            HeartbeatMonitorBuilder::new(TimeRange::new(ms(10), ms(60_000))),
        );
        // The monitor stays in its initial state.
        builder = builder.add_logic_monitor(
            &other_tag("logic", index),
            LogicMonitorBuilder::new(&state_a)
                .add_state(&state_a, &[state_b.view()])
                .add_state(&state_b, &[state_a.view()]),
        );
    }
    builder
}

/// Takes the monitors of [`add_other_monitors`], so that the health monitor can start.
fn take_other_monitors(
    health_monitor: &mut HealthMonitor,
) -> (Vec<DeadlineMonitor>, Vec<HeartbeatMonitor>, Vec<LogicMonitor>) {
    let deadline_monitors = (0..OTHER_MONITORS_PER_KIND)
        .map(|index| {
            health_monitor
                .get_deadline_monitor(&other_tag("deadline", index))
                .unwrap()
        })
        .collect();
    let heartbeat_monitors = (0..OTHER_MONITORS_PER_KIND)
        .map(|index| {
            health_monitor
                .get_heartbeat_monitor(&other_tag("heartbeat", index))
                .unwrap()
        })
        .collect();
    let logic_monitors = (0..OTHER_MONITORS_PER_KIND)
        .map(|index| health_monitor.get_logic_monitor(&other_tag("logic", index)).unwrap())
        .collect();
    (deadline_monitors, heartbeat_monitors, logic_monitors)
}

/// Times of the longest report, and whether the worker notified alive after the crowded measurement.
struct Times {
    baseline: Duration,
    aged: Duration,
    crowded: Duration,
    notified_after_crowded: bool,
}

impl Times {
    fn assert_independent(&self) {
        /// Largest allowed ratio of the aged or the crowded time to the baseline time.
        const MAX_RATIO: f64 = 3.0;
        let message = format!(
            "longest call: baseline {} ns, aged {} ns, crowded {} ns",
            self.baseline.as_nanos(),
            self.aged.as_nanos(),
            self.crowded.as_nanos()
        );
        let limit = self.baseline.mul_f64(MAX_RATIO);
        assert!(self.aged < limit, "aged too slow, {message}");
        assert!(self.crowded < limit, "crowded too slow, {message}");
    }
}

/// Measures `report` on the monitor of `add_measured` in the three variants of the module documentation.
///
/// `take_measured` takes the monitor from the health monitor.
/// `check` runs after each measurement.
fn measure<M>(
    add_measured: impl Fn(HealthMonitorBuilder) -> HealthMonitorBuilder,
    take_measured: impl Fn(&mut HealthMonitor) -> M,
    mut report: impl FnMut(&mut M),
    check: impl Fn(&mut M),
) -> Times {
    const AGEING_CALLS: usize = 1_000_000;
    let mut alone = add_measured(builder()).build().unwrap();
    let mut monitor = take_measured(&mut alone);
    let baseline = longest_call(|| report(&mut monitor));
    check(&mut monitor);

    for _ in 0..AGEING_CALLS {
        report(&mut monitor);
    }
    let aged = longest_call(|| report(&mut monitor));
    check(&mut monitor);

    let mut crowded = add_other_monitors(add_measured(builder())).build().unwrap();
    let _other_monitors = take_other_monitors(&mut crowded);
    let mut monitor = take_measured(&mut crowded);
    crowded.start().unwrap();
    assert!(
        wait_for_notification_after(NOTIFICATIONS.load(Ordering::Relaxed)),
        "the worker does not notify alive before the crowded measurement"
    );
    let crowded_time = longest_call(|| report(&mut monitor));
    check(&mut monitor);
    let notified_after_crowded = wait_for_notification_after(NOTIFICATIONS.load(Ordering::Relaxed));

    Times {
        baseline,
        aged,
        crowded: crowded_time,
        notified_after_crowded,
    }
}

#[test]
fn heartbeat_time_depends_only_on_its_monitor() {
    setup();
    let monitor_tag = MonitorTag::new("measured heartbeat monitor");

    let times = measure(
        |builder| {
            builder.add_heartbeat_monitor(
                &monitor_tag,
                HeartbeatMonitorBuilder::new(TimeRange::new(ms(10), ms(60_000))),
            )
        },
        |health_monitor| health_monitor.get_heartbeat_monitor(&monitor_tag).unwrap(),
        |monitor| monitor.heartbeat(),
        |_| {},
    );

    // Many heartbeats in one cycle fail the next evaluation.
    // The worker stops after that evaluation.
    // A heartbeat takes the same steps before and after that evaluation.
    times.assert_independent();
}

#[test]
fn deadline_start_and_stop_time_depends_only_on_its_monitor() {
    setup();
    let monitor_tag = MonitorTag::new("measured deadline monitor");
    let deadline_tag = DeadlineTag::new("measured deadline");

    let times = measure(
        |builder| {
            builder.add_deadline_monitor(
                &monitor_tag,
                DeadlineMonitorBuilder::new().add_deadline(&deadline_tag, TimeRange::new(ms(0), ms(5000))),
            )
        },
        |health_monitor| -> (DeadlineMonitor, Deadline) {
            let deadline_monitor = health_monitor.get_deadline_monitor(&monitor_tag).unwrap();
            let deadline = deadline_monitor.get_deadline(&deadline_tag).unwrap();
            (deadline_monitor, deadline)
        },
        |(_, deadline)| {
            if let Ok(handle) = deadline.start() {
                handle.stop();
            }
        },
        // A start fails after a failed stop.
        |(_, deadline)| assert!(deadline.start().is_ok()),
    );

    assert!(
        times.notified_after_crowded,
        "an evaluation failed during the crowded measurement"
    );
    times.assert_independent();
}

#[test]
fn transition_time_depends_only_on_its_monitor() {
    setup();
    let monitor_tag = MonitorTag::new("measured logic monitor");
    let state_a = StateTag::new("measured first state");
    let state_b = StateTag::new("measured second state");

    // One report is a transition from A to B and one back, so every report starts in A.
    let times = measure(
        |builder| {
            builder.add_logic_monitor(
                &monitor_tag,
                LogicMonitorBuilder::new(&state_a)
                    .add_state(&state_a, &[state_b.view()])
                    .add_state(&state_b, &[state_a.view()]),
            )
        },
        |health_monitor| health_monitor.get_logic_monitor(&monitor_tag).unwrap(),
        |monitor| {
            let _ = monitor.transition(&state_b);
            let _ = monitor.transition(&state_a);
        },
        // A failed transition leaves the monitor in an error state.
        // `state` fails then.
        |monitor| assert_eq!(monitor.state().unwrap(), state_a.view()),
    );

    assert!(
        times.notified_after_crowded,
        "an evaluation failed during the crowded measurement"
    );
    times.assert_independent();
}
