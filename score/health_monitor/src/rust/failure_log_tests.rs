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

//! Checks that the health monitor logs each detected failure with the monitor tag and the failure type.
//!
//! The tests evaluate the monitors on the mock clock of the test thread, so they need no worker thread.
//! They install a global logger of their own, so only the `failure_log_tests` target runs them.
//! The logger keeps the lines of each thread apart, so the tests can run in parallel.
//! Every time in the tests is an offset from the creation of the monitor.

use crate::common::{Instant, Monitor, MonitorEvaluator, TimeRange};
use crate::deadline::{DeadlineMonitor, DeadlineMonitorBuilder};
use crate::heartbeat::{HeartbeatMonitor, HeartbeatMonitorBuilder};
use crate::logic::LogicMonitorBuilder;
use crate::mock_time::MockClock;
use crate::protected_memory::ProtectedMemoryAllocator;
use crate::tag::MonitorTag;
use core::cell::RefCell;
use core::fmt::Display;
use core::time::Duration;
use score_log::fmt::{write, FormatSpec, Result as FmtResult, ScoreWrite};
use score_log::{Level, LevelFilter, Log, Metadata, Record};
use std::sync::Once;

std::thread_local! {
    /// Lines that the current thread logged.
    static LINES: RefCell<Vec<String>> = const { RefCell::new(Vec::new()) };
}

/// Writer that appends the text of each value to a string.
struct StringWriter(String);

impl StringWriter {
    fn append<T: Display + ?Sized>(&mut self, value: &T) -> FmtResult {
        self.0.push_str(&value.to_string());
        Ok(())
    }
}

impl ScoreWrite for StringWriter {
    fn write_bool(&mut self, value: &bool, _spec: &FormatSpec) -> FmtResult {
        self.append(value)
    }

    fn write_f32(&mut self, value: &f32, _spec: &FormatSpec) -> FmtResult {
        self.append(value)
    }

    fn write_f64(&mut self, value: &f64, _spec: &FormatSpec) -> FmtResult {
        self.append(value)
    }

    fn write_i8(&mut self, value: &i8, _spec: &FormatSpec) -> FmtResult {
        self.append(value)
    }

    fn write_i16(&mut self, value: &i16, _spec: &FormatSpec) -> FmtResult {
        self.append(value)
    }

    fn write_i32(&mut self, value: &i32, _spec: &FormatSpec) -> FmtResult {
        self.append(value)
    }

    fn write_i64(&mut self, value: &i64, _spec: &FormatSpec) -> FmtResult {
        self.append(value)
    }

    fn write_u8(&mut self, value: &u8, _spec: &FormatSpec) -> FmtResult {
        self.append(value)
    }

    fn write_u16(&mut self, value: &u16, _spec: &FormatSpec) -> FmtResult {
        self.append(value)
    }

    fn write_u32(&mut self, value: &u32, _spec: &FormatSpec) -> FmtResult {
        self.append(value)
    }

    fn write_u64(&mut self, value: &u64, _spec: &FormatSpec) -> FmtResult {
        self.append(value)
    }

    fn write_str(&mut self, value: &str, _spec: &FormatSpec) -> FmtResult {
        self.append(value)
    }
}

/// Logger that keeps the text of each warning and error in `LINES` of the thread that logs.
struct CapturingLogger;

impl Log for CapturingLogger {
    fn enabled(&self, metadata: &Metadata) -> bool {
        metadata.level() <= Level::Warn
    }

    fn context(&self) -> &str {
        "TEST"
    }

    fn log(&self, record: &Record) {
        let mut line = StringWriter(String::new());
        if write(&mut line, *record.args()).is_ok() {
            LINES.with(|lines| lines.borrow_mut().push(line.0));
        }
    }

    fn flush(&self) {}
}

static LOGGER: Once = Once::new();

/// Installs `CapturingLogger` once and clears the lines of the current thread.
fn start_capture() {
    LOGGER.call_once(|| {
        assert!(score_log::set_global_logger(Box::new(CapturingLogger)).is_ok());
        score_log::set_max_level(LevelFilter::Warn);
    });
    LINES.with(|lines| lines.borrow_mut().clear());
}

/// Takes the lines that the current thread logged since `start_capture`.
fn take_lines() -> Vec<String> {
    LINES.with(|lines| core::mem::take(&mut *lines.borrow_mut()))
}

const DEADLINE: &str = "deadline";

fn ms(millis: u64) -> Duration {
    Duration::from_millis(millis)
}

fn range() -> TimeRange {
    TimeRange::new(ms(80), ms(120))
}

/// Moves the clock of the test thread to `time` after `creation`.
fn advance_to(creation: Instant, time: Duration) {
    MockClock::advance(time.saturating_sub(creation.elapsed()));
}

/// Returns a monitor whose deadline `DEADLINE` has the range `range()`.
fn deadline_monitor(tag: &str) -> DeadlineMonitor {
    DeadlineMonitorBuilder::new()
        .add_deadline(DEADLINE, range())
        .build(MonitorTag::new(tag), &ProtectedMemoryAllocator {})
        .unwrap()
}

/// Returns a monitor with the range `range()` and an internal processing cycle of 100 ms.
fn heartbeat_monitor(tag: &str) -> HeartbeatMonitor {
    HeartbeatMonitorBuilder::new(range())
        .build(MonitorTag::new(tag), ms(100), &ProtectedMemoryAllocator {})
        .unwrap()
}

/// Expects that `monitor` fails at `time` and logs one line with `tag` and `failure`.
fn expect_logged_failure(monitor: &impl Monitor, creation: Instant, time: Duration, tag: &str, failure: &str) {
    advance_to(creation, time);
    // Reporting calls can log too, so only the lines of the evaluation count.
    start_capture();

    assert!(!monitor.get_eval_handle().evaluate(creation));

    let lines = take_lines();
    assert_eq!(lines.len(), 1, "{lines:?}");
    assert!(lines[0].contains(tag), "{lines:?}");
    assert!(lines[0].contains(failure), "{lines:?}");
}

#[test]
#[ignore = "installs a global logger, runs in the failure_log_tests target"]
fn early_stop_is_logged() {
    let monitor = deadline_monitor("early deadline monitor");
    let creation = Instant::now();
    let mut deadline = monitor.get_deadline(DEADLINE).unwrap();
    advance_to(creation, ms(10));
    let handle = deadline.start().unwrap();
    advance_to(creation, ms(20));
    handle.stop();

    expect_logged_failure(
        &monitor,
        creation,
        ms(20),
        "early deadline monitor",
        "finished too early",
    );
}

#[test]
#[ignore = "installs a global logger, runs in the failure_log_tests target"]
fn missed_deadline_is_logged() {
    let monitor = deadline_monitor("missed deadline monitor");
    let creation = Instant::now();
    let mut deadline = monitor.get_deadline(DEADLINE).unwrap();
    advance_to(creation, ms(10));
    let _handle = deadline.start().unwrap();

    expect_logged_failure(&monitor, creation, ms(131), "missed deadline monitor", "missed!");
}

#[test]
#[ignore = "installs a global logger, runs in the failure_log_tests target"]
fn late_stop_is_logged() {
    let monitor = deadline_monitor("late deadline monitor");
    let creation = Instant::now();
    let mut deadline = monitor.get_deadline(DEADLINE).unwrap();
    advance_to(creation, ms(10));
    let handle = deadline.start().unwrap();
    // The maximum ends at 130 ms, so the stop is late and leaves the deadline running for the evaluation.
    advance_to(creation, ms(131));
    handle.stop();

    expect_logged_failure(&monitor, creation, ms(131), "late deadline monitor", "missed!");
}

#[test]
#[ignore = "installs a global logger, runs in the failure_log_tests target"]
fn early_heartbeat_is_logged() {
    let monitor = heartbeat_monitor("early heartbeat monitor");
    let creation = Instant::now();
    advance_to(creation, ms(79));
    monitor.heartbeat();

    expect_logged_failure(
        &monitor,
        creation,
        ms(100),
        "early heartbeat monitor",
        "Heartbeat occurred too early",
    );
}

#[test]
#[ignore = "installs a global logger, runs in the failure_log_tests target"]
fn late_heartbeat_is_logged() {
    let monitor = heartbeat_monitor("late heartbeat monitor");
    let creation = Instant::now();
    advance_to(creation, ms(121));
    monitor.heartbeat();

    expect_logged_failure(
        &monitor,
        creation,
        ms(121),
        "late heartbeat monitor",
        "Heartbeat occurred too late",
    );
}

#[test]
#[ignore = "installs a global logger, runs in the failure_log_tests target"]
fn missing_heartbeat_is_logged() {
    let monitor = heartbeat_monitor("missing heartbeat monitor");
    let creation = Instant::now();

    expect_logged_failure(
        &monitor,
        creation,
        ms(121),
        "missing heartbeat monitor",
        "No heartbeat detected",
    );
}

#[test]
#[ignore = "installs a global logger, runs in the failure_log_tests target"]
fn multiple_heartbeats_are_logged() {
    let monitor = heartbeat_monitor("multiple heartbeat monitor");
    let creation = Instant::now();
    advance_to(creation, ms(90));
    monitor.heartbeat();
    advance_to(creation, ms(100));
    monitor.heartbeat();

    expect_logged_failure(
        &monitor,
        creation,
        ms(100),
        "multiple heartbeat monitor",
        "Multiple heartbeats detected",
    );
}

#[test]
#[ignore = "installs a global logger, runs in the failure_log_tests target"]
fn invalid_transition_is_logged() {
    let monitor = LogicMonitorBuilder::new("a")
        .add_state("a", &["b".into()])
        .add_state("b", &["a".into()])
        .build(
            MonitorTag::new("invalid transition monitor"),
            &ProtectedMemoryAllocator {},
        )
        .unwrap();
    let creation = Instant::now();
    assert!(monitor.transition("a").is_err());

    expect_logged_failure(
        &monitor,
        creation,
        ms(100),
        "invalid transition monitor",
        "error observed: InvalidTransition",
    );
}
