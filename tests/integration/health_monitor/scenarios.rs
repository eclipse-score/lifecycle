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

// A scenario calls `Harness::report_running` after it starts its Health Monitor.
// It must notice an exit request well within `shutdown_timeout_ms` in config.json.
// On an exit request it returns `Harness::report_exited` while its Health Monitor still exists.

use crate::{Fault, Harness};
use health_monitoring_lib::deadline::DeadlineMonitorBuilder;
use health_monitoring_lib::heartbeat::HeartbeatMonitorBuilder;
use health_monitoring_lib::logic::LogicMonitorBuilder;
use health_monitoring_lib::{DeadlineTagView, HealthMonitorBuilder, MonitorTagView, StateTagView, TimeRange};
use std::time::{Duration, Instant};

// A short cycle, so a stall of the target rarely puts two heartbeats into one check.
const INTERNAL_PROCESSING_CYCLE: Duration = Duration::from_millis(10);
const SUPERVISOR_API_CYCLE: Duration = Duration::from_millis(50);

pub(crate) fn run_heartbeat_scenario(fault: Option<Fault>, harness: &Harness) -> Result<(), String> {
    // HEARTBEAT_PERIOD plus a stall of the target of about 1 s stays below HEARTBEAT_MAX.
    const HEARTBEAT_MIN: Duration = Duration::from_millis(100);
    const HEARTBEAT_MAX: Duration = Duration::from_millis(1500);
    const HEARTBEAT_PERIOD: Duration = Duration::from_millis(200);

    let heartbeat_range = TimeRange::from_range(HEARTBEAT_MIN, HEARTBEAT_MAX)
        .map_err(|error| format!("Invalid heartbeat range: {error:?}"))?;
    let heartbeat_monitor_tag = MonitorTagView::new("hm_app_heartbeat");
    let mut health_monitor = HealthMonitorBuilder::new()
        .add_heartbeat_monitor(heartbeat_monitor_tag, HeartbeatMonitorBuilder::new(heartbeat_range))
        .with_internal_processing_cycle(INTERNAL_PROCESSING_CYCLE)
        .with_supervisor_api_cycle(SUPERVISOR_API_CYCLE)
        .build()
        .map_err(|error| format!("Couldn't build the Health Monitor: {error:?}"))?;

    let monitor = health_monitor
        .get_heartbeat_monitor(heartbeat_monitor_tag)
        .map_err(|error| format!("Couldn't get the heartbeat monitor: {error:?}"))?;

    health_monitor
        .start()
        .map_err(|error| format!("Couldn't start the Health Monitor: {error:?}"))?;
    // The range of the first heartbeat starts at start().
    let mut next_heartbeat = Instant::now() + HEARTBEAT_PERIOD;
    harness.report_running()?;

    while !harness.exit_requested() {
        std::thread::sleep(next_heartbeat.saturating_duration_since(Instant::now()));
        let inject_fault = harness.take_fault_request() && fault.is_some();

        if inject_fault && fault == Some(Fault::Missing) {
            println!("hm_app: fault injected: missing");
            // Longer than HEARTBEAT_MAX plus the alive supervision timeout in config.json, so the failure is detected.
            harness.sleep_unless_exit_requested(Duration::from_millis(4000));
        }

        monitor.heartbeat();

        if inject_fault && fault == Some(Fault::TooFrequent) {
            println!("hm_app: fault injected: too_frequent");
            std::thread::sleep(Duration::from_millis(20)); // Below HEARTBEAT_MIN.
            monitor.heartbeat();
        }

        next_heartbeat = Instant::now() + HEARTBEAT_PERIOD;
    }
    harness.report_exited()
}

pub(crate) fn run_deadline_scenario(fault: Option<Fault>, harness: &Harness) -> Result<(), String> {
    // DEADLINE_WORK plus a stall of the target of about 1 s stays below DEADLINE_MAX.
    const DEADLINE_MIN: Duration = Duration::from_millis(100);
    const DEADLINE_MAX: Duration = Duration::from_millis(1500);
    const DEADLINE_WORK: Duration = Duration::from_millis(200);

    let deadline_range = TimeRange::from_range(DEADLINE_MIN, DEADLINE_MAX)
        .map_err(|error| format!("Invalid deadline range: {error:?}"))?;
    let deadline_monitor_tag = MonitorTagView::new("hm_app_deadline");
    let deadline_tag = DeadlineTagView::new("hm_app_work");
    let mut health_monitor = HealthMonitorBuilder::new()
        .add_deadline_monitor(
            deadline_monitor_tag,
            DeadlineMonitorBuilder::new().add_deadline(deadline_tag, deadline_range),
        )
        .with_internal_processing_cycle(INTERNAL_PROCESSING_CYCLE)
        .with_supervisor_api_cycle(SUPERVISOR_API_CYCLE)
        .build()
        .map_err(|error| format!("Couldn't build the Health Monitor: {error:?}"))?;

    let monitor = health_monitor
        .get_deadline_monitor(deadline_monitor_tag)
        .map_err(|error| format!("Couldn't get the deadline monitor: {error:?}"))?;
    let mut deadline = monitor
        .get_deadline(deadline_tag)
        .map_err(|error| format!("Couldn't get the deadline: {error:?}"))?;

    health_monitor
        .start()
        .map_err(|error| format!("Couldn't start the Health Monitor: {error:?}"))?;
    harness.report_running()?;

    while !harness.exit_requested() {
        let inject_fault = harness.take_fault_request() && fault.is_some();

        let handle = match deadline.start() {
            Ok(handle) => handle,
            Err(error) => {
                // After a failure, keep running until the Launch Manager ends the application.
                println!("hm_app: deadline start failed: {error:?}");
                std::thread::sleep(DEADLINE_WORK);
                continue;
            },
        };

        if inject_fault && fault == Some(Fault::NotStopped) {
            println!("hm_app: fault injected: not_stopped");
            // Never dropped on purpose, so the deadline is never stopped.
            std::mem::forget(handle);
            std::thread::sleep(DEADLINE_WORK);
            continue;
        }

        let mut work = DEADLINE_WORK;
        if inject_fault && fault == Some(Fault::TooEarly) {
            println!("hm_app: fault injected: too_early");
            work = Duration::from_millis(0); // Below DEADLINE_MIN.
        }
        std::thread::sleep(work);
        handle.stop();
    }
    harness.report_exited()
}

pub(crate) fn run_logic_scenario(fault: Option<Fault>, harness: &Harness) -> Result<(), String> {
    let logic_monitor_tag = MonitorTagView::new("hm_app_logic");
    let states = [
        StateTagView::new("idle"),
        StateTagView::new("working"),
        StateTagView::new("reporting"),
    ];
    // idle is added last, so a monitor that starts in the first added state fails.
    let mut health_monitor = HealthMonitorBuilder::new()
        .add_logic_monitor(
            logic_monitor_tag,
            LogicMonitorBuilder::new(states[0])
                .add_state(states[1], &[states[2]])
                .add_state(states[2], &[states[0]])
                .add_state(states[0], &[states[1]]),
        )
        .with_internal_processing_cycle(INTERNAL_PROCESSING_CYCLE)
        .with_supervisor_api_cycle(SUPERVISOR_API_CYCLE)
        .build()
        .map_err(|error| format!("Couldn't build the Health Monitor: {error:?}"))?;

    let monitor = health_monitor
        .get_logic_monitor(logic_monitor_tag)
        .map_err(|error| format!("Couldn't get the logic monitor: {error:?}"))?;

    health_monitor
        .start()
        .map_err(|error| format!("Couldn't start the Health Monitor: {error:?}"))?;
    harness.report_running()?;

    let mut current = 0;
    let mut transitions_reported = true;
    while !harness.exit_requested() {
        std::thread::sleep(Duration::from_millis(100));
        let inject_fault = harness.take_fault_request() && fault.is_some();
        if !transitions_reported {
            continue;
        }

        let mut next = (current + 1) % states.len();
        let mut target = states[next];
        if inject_fault && fault == Some(Fault::InvalidTransition) {
            println!("hm_app: fault injected: invalid_transition");
            next = (current + 2) % states.len();
            target = states[next];
        }
        if inject_fault && fault == Some(Fault::UnknownState) {
            println!("hm_app: fault injected: unknown_state");
            target = StateTagView::new("unknown");
            // Stop the transitions, so only the unknown state can cause the detection.
            transitions_reported = false;
        }

        match monitor.transition(target) {
            Ok(_) => current = next,
            Err(error) => println!("hm_app: transition failed: {error:?}"),
        }
    }
    harness.report_exited()
}
