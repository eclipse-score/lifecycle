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
//! The global logger of this test binary keeps the text of each warning and error.
//! Each test uses its own monitor tag, so the tests can run in parallel.

use core::time::Duration;
use health_monitoring_lib::deadline::DeadlineMonitorBuilder;
use health_monitoring_lib::heartbeat::{HeartbeatMonitor, HeartbeatMonitorBuilder};
use health_monitoring_lib::logic::LogicMonitorBuilder;
use health_monitoring_lib::{HealthMonitor, HealthMonitorBuilder, TimeRange};
use score_log::fmt::{write, FormatSpec, Result as FmtResult, ScoreWrite};
use score_log::{Level, LevelFilter, Log, Metadata, Record};
use std::sync::{Mutex, Once, PoisonError};
use std::time::Instant;

static LINES: Mutex<Vec<String>> = Mutex::new(Vec::new());

/// Writer that appends each value to a string.
struct StringWriter(String);

macro_rules! append_with_to_string {
    ($($method:ident: $type:ty),+ $(,)?) => {
        $(fn $method(&mut self, value: &$type, _spec: &FormatSpec) -> FmtResult {
            self.0.push_str(&value.to_string());
            Ok(())
        })+
    };
}

impl ScoreWrite for StringWriter {
    append_with_to_string!(
        write_bool: bool,
        write_f32: f32,
        write_f64: f64,
        write_i8: i8,
        write_i16: i16,
        write_i32: i32,
        write_i64: i64,
        write_u8: u8,
        write_u16: u16,
        write_u32: u32,
        write_u64: u64,
        write_str: str,
    );
}

/// Logger that keeps the text of each record in `LINES`.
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
            LINES.lock().unwrap_or_else(PoisonError::into_inner).push(line.0);
        }
    }

    fn flush(&self) {}
}

static LOGGER: Once = Once::new();

fn setup() {
    LOGGER.call_once(|| {
        assert!(score_log::set_global_logger(Box::new(CapturingLogger)).is_ok());
        score_log::set_max_level(LevelFilter::Warn);
    });
}

fn ms(millis: u64) -> Duration {
    Duration::from_millis(millis)
}

/// Waits up to 5 s for a log line with every text of `parts`.
fn wait_for_line_with(parts: &[&str]) -> bool {
    let wait_end = Instant::now() + Duration::from_secs(5);
    while Instant::now() < wait_end {
        let found = LINES
            .lock()
            .unwrap_or_else(PoisonError::into_inner)
            .iter()
            .any(|line| parts.iter().all(|part| line.contains(part)));
        if found {
            return true;
        }
        std::thread::sleep(ms(1));
    }
    false
}

/// A builder with both cycles set to `cycle`.
fn builder(cycle: Duration) -> HealthMonitorBuilder {
    HealthMonitorBuilder::new()
        .with_internal_processing_cycle(cycle)
        .with_supervisor_api_cycle(cycle)
}

/// Starts a health monitor with one heartbeat monitor.
fn start_heartbeat_monitor(tag: &str, range: TimeRange, cycle: Duration) -> (HealthMonitor, HeartbeatMonitor) {
    let mut health_monitor = builder(cycle)
        .add_heartbeat_monitor(tag, HeartbeatMonitorBuilder::new(range))
        .build()
        .unwrap();
    let heartbeat_monitor = health_monitor.get_heartbeat_monitor(tag).unwrap();
    health_monitor.start().unwrap();
    (health_monitor, heartbeat_monitor)
}

#[test]
fn deadline_stopped_too_early_is_logged() {
    setup();
    let mut health_monitor = builder(ms(5))
        .add_deadline_monitor(
            "early_deadline_monitor",
            DeadlineMonitorBuilder::new().add_deadline("early_deadline", TimeRange::new(ms(60_000), ms(120_000))),
        )
        .build()
        .unwrap();
    let deadline_monitor = health_monitor.get_deadline_monitor("early_deadline_monitor").unwrap();
    let mut deadline = deadline_monitor.get_deadline("early_deadline").unwrap();
    health_monitor.start().unwrap();

    deadline.start().unwrap().stop();

    assert!(wait_for_line_with(&["early_deadline_monitor", "finished too early"]));
}

#[test]
fn missed_deadline_is_logged() {
    setup();
    let mut health_monitor = builder(ms(5))
        .add_deadline_monitor(
            "missed_deadline_monitor",
            DeadlineMonitorBuilder::new().add_deadline("missed_deadline", TimeRange::new(ms(0), ms(10))),
        )
        .build()
        .unwrap();
    let deadline_monitor = health_monitor.get_deadline_monitor("missed_deadline_monitor").unwrap();
    let mut deadline = deadline_monitor.get_deadline("missed_deadline").unwrap();
    health_monitor.start().unwrap();

    let _handle = deadline.start().unwrap();

    assert!(wait_for_line_with(&["missed_deadline_monitor", "missed!"]));
}

#[test]
fn early_heartbeat_is_logged() {
    setup();
    let range = TimeRange::new(ms(60_000), ms(120_000));
    let (_health_monitor, heartbeat_monitor) = start_heartbeat_monitor("early_heartbeat_monitor", range, ms(5));

    heartbeat_monitor.heartbeat();

    assert!(wait_for_line_with(&[
        "early_heartbeat_monitor",
        "Heartbeat occurred too early"
    ]));
}

#[test]
fn late_heartbeat_is_logged() {
    setup();
    let range = TimeRange::new(ms(501), ms(510));
    // The first evaluation comes 1000 ms after the start, so it sees the heartbeat and not a missing one.
    let (_health_monitor, heartbeat_monitor) = start_heartbeat_monitor("late_heartbeat_monitor", range, ms(1000));

    std::thread::sleep(ms(750));
    heartbeat_monitor.heartbeat();

    assert!(wait_for_line_with(&[
        "late_heartbeat_monitor",
        "Heartbeat occurred too late"
    ]));
}

#[test]
fn missing_heartbeat_is_logged() {
    setup();
    let range = TimeRange::new(ms(10), ms(20));
    let (_health_monitor, _heartbeat_monitor) = start_heartbeat_monitor("missing_heartbeat_monitor", range, ms(5));

    assert!(wait_for_line_with(&[
        "missing_heartbeat_monitor",
        "No heartbeat detected"
    ]));
}

#[test]
fn multiple_heartbeats_are_logged() {
    setup();
    let range = TimeRange::new(ms(60_000), ms(120_000));
    // The first evaluation comes 200 ms after the start, so it sees both heartbeats.
    let (_health_monitor, heartbeat_monitor) = start_heartbeat_monitor("multiple_heartbeat_monitor", range, ms(200));

    heartbeat_monitor.heartbeat();
    heartbeat_monitor.heartbeat();

    assert!(wait_for_line_with(&[
        "multiple_heartbeat_monitor",
        "Multiple heartbeats detected"
    ]));
}

#[test]
fn invalid_transition_is_logged() {
    setup();
    let mut health_monitor = builder(ms(5))
        .add_logic_monitor(
            "invalid_transition_monitor",
            LogicMonitorBuilder::new("state1")
                .add_state("state1", &["state2".into()])
                .add_state("state2", &["state1".into()]),
        )
        .build()
        .unwrap();
    let logic_monitor = health_monitor.get_logic_monitor("invalid_transition_monitor").unwrap();
    health_monitor.start().unwrap();

    assert!(logic_monitor.transition("state1").is_err());

    assert!(wait_for_line_with(&[
        "invalid_transition_monitor",
        "error observed: InvalidTransition"
    ]));
}
