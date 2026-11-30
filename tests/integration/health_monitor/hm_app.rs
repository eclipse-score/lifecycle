// *******************************************************************************
// Copyright (c) 2026 Contributors to the Eclipse Foundation
//
// See the NOTICE file(s) distributed with this work for additional
// information regarding copyright ownership.
//
// This program and the accompanying materials are made available under the
// terms of the Apache License Version 2.0 which is available at
// https://www.apache.org/licenses/LICENSE-2.0
//
// SPDX-License-Identifier: Apache-2.0
// *******************************************************************************

//! Health Monitor test application (Rust), driven by the feature integration tests.
//!
//! Usage: hm_app_rust --monitor=heartbeat [--fault=missing|too_frequent]
//!        hm_app_rust --monitor=deadline [--fault=too_early|not_stopped]
//!        hm_app_rust --monitor=logic [--fault=invalid_transition|unknown_state]
//!
//! The application builds a Health Monitor with one monitor, reports Running and
//! then reports correctly. On SIGUSR1 it violates the supervision once, as selected
//! by --fault, and reports correctly again afterwards. A failed deadline or logic
//! monitor stays failed, so these scenarios then keep running without it. Without
//! --fault, SIGUSR1 is ignored. SIGTERM and SIGINT end the application. An unknown
//! argument, or a fault of another monitor, ends it with a failure exit code.
//!
//! Once it reports correctly, the application writes its PID to the file
//! `<PROCESSIDENTIFIER>.pid` in its working directory, so the test can find it.
//! When it ends because of SIGTERM or SIGINT, it writes its PID to the file
//! `<PROCESSIDENTIFIER>.exited`, so the test can tell a graceful termination from a kill.
//!
//! The application uses the Rust Health Monitor, which logs through the stdout
//! logger. hm_app.cpp implements the same behavior in C++ with the native C++
//! Health Monitor; keep both in sync.

use clap::{Parser, ValueEnum};
use health_monitoring_lib::deadline::DeadlineMonitorBuilder;
use health_monitoring_lib::heartbeat::HeartbeatMonitorBuilder;
use health_monitoring_lib::logic::LogicMonitorBuilder;
use health_monitoring_lib::{DeadlineTag, HealthMonitorBuilder, MonitorTag, StateTag, TimeRange};
use signal_hook::consts::{SIGINT, SIGTERM, SIGUSR1};
use std::process::ExitCode;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::time::{Duration, Instant};

// Health Monitor configuration, identical in hm_app.cpp.
const INTERNAL_PROCESSING_CYCLE: Duration = Duration::from_millis(10);
const SUPERVISOR_API_CYCLE: Duration = Duration::from_millis(50);

// The maxima tolerate a stall of the whole target of about 1 s: the regular
// period or work plus 1 s plus one internal cycle stays below the maximum.
// The short internal cycle keeps a heartbeat unevaluated for at most 10 ms, which
// makes it unlikely that a stall puts it and the next one into one evaluation.

// Heartbeat scenario: a heartbeat every 200 ms, allowed range 100 ms to 1500 ms.
const HEARTBEAT_MIN: Duration = Duration::from_millis(100);
const HEARTBEAT_MAX: Duration = Duration::from_millis(1500);
const HEARTBEAT_PERIOD: Duration = Duration::from_millis(200);
// Fault `missing`: no heartbeat for longer than the maximum of the range plus the alive timeout of
// the Launch Manager, so the Launch Manager detects it before the heartbeats resume.
const HEARTBEAT_PAUSE: Duration = Duration::from_millis(4000);
// Fault `too_frequent`: an additional heartbeat shortly after a regular one, more often than the range
// allows.
const HEARTBEAT_TOO_FREQUENT_DELAY: Duration = Duration::from_millis(20);

// Deadline scenario: a deadline around 200 ms of work, allowed range 100 ms to 1500 ms.
const DEADLINE_MIN: Duration = Duration::from_millis(100);
const DEADLINE_MAX: Duration = Duration::from_millis(1500);
const DEADLINE_WORK: Duration = Duration::from_millis(200);
// Fault `too_early`: the work is skipped, the deadline stops right after its start.
const DEADLINE_TOO_EARLY_WORK: Duration = Duration::from_millis(0);
// Fault `not_stopped`: the deadline is never stopped.

// Logic scenario: the states `idle`, `working` and `reporting` in this cycle, one
// transition every 100 ms. The logic monitor has no timing, so a stall cannot fail it.
const LOGIC_STEP_PERIOD: Duration = Duration::from_millis(100);
// Fault `invalid_transition`: one transition skips the next state of the cycle.
// Fault `unknown_state`: one transition goes to a state that is not in the graph. No transition
// follows, so only the unknown state can lead to a detection.

// Longest single sleep while an exit may be requested. The Launch Manager kills an application that
// does not end within `shutdown_timeout_ms` (1000 ms in config.json) after SIGTERM, so the graceful
// path must stay reachable well within that time. The other sleeps of the scenarios are at most 200 ms.
const MAX_SLEEP_SLICE: Duration = Duration::from_millis(50);

// Files written to the working directory, named `<PROCESSIDENTIFIER><suffix>`.
const PID_FILE_SUFFIX: &str = ".pid";
const EXITED_FILE_SUFFIX: &str = ".exited";

#[derive(Clone, Copy, PartialEq, Eq, ValueEnum)]
enum Monitor {
    Heartbeat,
    Deadline,
    Logic,
}

#[derive(Clone, Copy, PartialEq, Eq, ValueEnum)]
enum Fault {
    Missing,
    #[value(name = "too_frequent")]
    TooFrequent,
    #[value(name = "too_early")]
    TooEarly,
    #[value(name = "not_stopped")]
    NotStopped,
    #[value(name = "invalid_transition")]
    InvalidTransition,
    #[value(name = "unknown_state")]
    UnknownState,
}

#[derive(Parser)]
#[command(about = "Health Monitor test application")]
struct Args {
    #[arg(long, value_enum)]
    monitor: Monitor,

    #[arg(long, value_enum)]
    fault: Option<Fault>,
}

struct Signals {
    exit_requested: Arc<AtomicBool>,
    fault_requested: Arc<AtomicBool>,
}

impl Signals {
    fn register() -> std::io::Result<Self> {
        let exit_requested = Arc::new(AtomicBool::new(false));
        let fault_requested = Arc::new(AtomicBool::new(false));
        signal_hook::flag::register(SIGTERM, Arc::clone(&exit_requested))?;
        signal_hook::flag::register(SIGINT, Arc::clone(&exit_requested))?;
        signal_hook::flag::register(SIGUSR1, Arc::clone(&fault_requested))?;
        Ok(Self {
            exit_requested,
            fault_requested,
        })
    }

    fn exit_requested(&self) -> bool {
        self.exit_requested.load(Ordering::Relaxed)
    }

    /// Returns whether a fault was requested since the last call.
    fn take_fault_request(&self) -> bool {
        self.fault_requested.swap(false, Ordering::Relaxed)
    }
}

/// Sleeps for `duration` in slices of at most MAX_SLEEP_SLICE and returns early on SIGTERM or SIGINT.
/// std::thread::sleep() resumes after a signal, so a single long sleep would hide SIGTERM.
fn sleep_unless_exit_requested(duration: Duration, signals: &Signals) {
    let end = Instant::now() + duration;
    while !signals.exit_requested() {
        let left = end.saturating_duration_since(Instant::now());
        if left.is_zero() {
            break;
        }
        std::thread::sleep(left.min(MAX_SLEEP_SLICE));
    }
}

/// Writes the PID to `<PROCESSIDENTIFIER><suffix>` atomically, so the test never reads a partial file.
fn write_pid_to_file(suffix: &str) -> Result<(), String> {
    let identifier = std::env::var("PROCESSIDENTIFIER").map_err(|_| "PROCESSIDENTIFIER is not set".to_string())?;
    let file = format!("{identifier}{suffix}");
    let tmp_file = format!("{file}.tmp");
    std::fs::write(&tmp_file, format!("{}\n", std::process::id()))
        .map_err(|error| format!("Couldn't write {tmp_file}: {error}"))?;
    std::fs::rename(&tmp_file, &file).map_err(|error| format!("Couldn't rename {tmp_file} to {file}: {error}"))
}

fn run_heartbeat_scenario(fault: Option<Fault>, signals: &Signals) -> Result<(), String> {
    let monitor_tag = MonitorTag::from("hm_app_heartbeat");
    let mut health_monitor = HealthMonitorBuilder::new()
        .add_heartbeat_monitor(
            monitor_tag,
            HeartbeatMonitorBuilder::new(TimeRange::new(HEARTBEAT_MIN, HEARTBEAT_MAX)),
        )
        .with_internal_processing_cycle(INTERNAL_PROCESSING_CYCLE)
        .with_supervisor_api_cycle(SUPERVISOR_API_CYCLE)
        .build()
        .map_err(|error| format!("Couldn't build the Health Monitor: {error:?}"))?;

    let monitor = health_monitor
        .get_heartbeat_monitor(monitor_tag)
        .ok_or("Couldn't get the heartbeat monitor")?;

    health_monitor.start();
    // The first heartbeat is expected within the range, counted from the start of the Health Monitor.
    let mut next_heartbeat = Instant::now() + HEARTBEAT_PERIOD;
    if !lifecycle_client_rs::report_running() {
        return Err("Couldn't report Running".to_string());
    }
    write_pid_to_file(PID_FILE_SUFFIX)?;

    while !signals.exit_requested() {
        std::thread::sleep(next_heartbeat.saturating_duration_since(Instant::now()));
        let inject_fault = signals.take_fault_request() && fault.is_some();

        if inject_fault && fault == Some(Fault::Missing) {
            println!("hm_app: fault injected: missing");
            sleep_unless_exit_requested(HEARTBEAT_PAUSE, signals);
        }

        monitor.heartbeat();

        if inject_fault && fault == Some(Fault::TooFrequent) {
            println!("hm_app: fault injected: too_frequent");
            std::thread::sleep(HEARTBEAT_TOO_FREQUENT_DELAY);
            monitor.heartbeat();
        }

        next_heartbeat = Instant::now() + HEARTBEAT_PERIOD;
    }
    // Only reached on SIGTERM or SIGINT: a killed application never writes this file.
    write_pid_to_file(EXITED_FILE_SUFFIX)
}

fn run_deadline_scenario(fault: Option<Fault>, signals: &Signals) -> Result<(), String> {
    let monitor_tag = MonitorTag::from("hm_app_deadline");
    let deadline_tag = DeadlineTag::from("hm_app_work");
    let mut health_monitor = HealthMonitorBuilder::new()
        .add_deadline_monitor(
            monitor_tag,
            DeadlineMonitorBuilder::new().add_deadline(deadline_tag, TimeRange::new(DEADLINE_MIN, DEADLINE_MAX)),
        )
        .with_internal_processing_cycle(INTERNAL_PROCESSING_CYCLE)
        .with_supervisor_api_cycle(SUPERVISOR_API_CYCLE)
        .build()
        .map_err(|error| format!("Couldn't build the Health Monitor: {error:?}"))?;

    let monitor = health_monitor
        .get_deadline_monitor(monitor_tag)
        .ok_or("Couldn't get the deadline monitor")?;
    let mut deadline = monitor
        .get_deadline(deadline_tag)
        .map_err(|error| format!("Couldn't get the deadline: {error:?}"))?;

    health_monitor.start();
    if !lifecycle_client_rs::report_running() {
        return Err("Couldn't report Running".to_string());
    }
    write_pid_to_file(PID_FILE_SUFFIX)?;

    while !signals.exit_requested() {
        let inject_fault = signals.take_fault_request() && fault.is_some();

        let handle = match deadline.start() {
            Ok(handle) => handle,
            Err(error) => {
                // A failed deadline stays failed: keep running until the Launch Manager ends the application.
                println!("hm_app: deadline start failed: {error:?}");
                std::thread::sleep(DEADLINE_WORK);
                continue;
            },
        };

        if inject_fault && fault == Some(Fault::NotStopped) {
            println!("hm_app: fault injected: not_stopped");
            // Never dropped, so the deadline is never stopped, like the leaked handle in hm_app.cpp.
            std::mem::forget(handle);
            std::thread::sleep(DEADLINE_WORK);
            continue;
        }

        let mut work = DEADLINE_WORK;
        if inject_fault && fault == Some(Fault::TooEarly) {
            println!("hm_app: fault injected: too_early");
            work = DEADLINE_TOO_EARLY_WORK;
        }
        std::thread::sleep(work);
        handle.stop();
    }
    // Only reached on SIGTERM or SIGINT: a killed application never writes this file.
    write_pid_to_file(EXITED_FILE_SUFFIX)
}

fn run_logic_scenario(fault: Option<Fault>, signals: &Signals) -> Result<(), String> {
    let monitor_tag = MonitorTag::from("hm_app_logic");
    let states = [
        StateTag::from("idle"),
        StateTag::from("working"),
        StateTag::from("reporting"),
    ];
    let unknown_state = StateTag::from("unknown");
    let mut health_monitor = HealthMonitorBuilder::new()
        .add_logic_monitor(
            monitor_tag,
            LogicMonitorBuilder::new(states[0])
                .add_state(states[0], &[states[1]])
                .add_state(states[1], &[states[2]])
                .add_state(states[2], &[states[0]]),
        )
        .with_internal_processing_cycle(INTERNAL_PROCESSING_CYCLE)
        .with_supervisor_api_cycle(SUPERVISOR_API_CYCLE)
        .build()
        .map_err(|error| format!("Couldn't build the Health Monitor: {error:?}"))?;

    let monitor = health_monitor
        .get_logic_monitor(monitor_tag)
        .ok_or("Couldn't get the logic monitor")?;

    health_monitor.start();
    if !lifecycle_client_rs::report_running() {
        return Err("Couldn't report Running".to_string());
    }
    write_pid_to_file(PID_FILE_SUFFIX)?;

    let mut current = 0;
    let mut transitions_reported = true;
    while !signals.exit_requested() {
        std::thread::sleep(LOGIC_STEP_PERIOD);
        let inject_fault = signals.take_fault_request() && fault.is_some();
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
            target = unknown_state;
            transitions_reported = false;
        }

        match monitor.transition(target) {
            Ok(_) => current = next,
            // A failed logic monitor stays failed: keep running until the Launch Manager ends the application.
            Err(error) => println!("hm_app: transition failed: {error:?}"),
        }
    }
    // Only reached on SIGTERM or SIGINT: a killed application never writes this file.
    write_pid_to_file(EXITED_FILE_SUFFIX)
}

fn main() -> ExitCode {
    let args = Args::parse();
    let signals = match Signals::register() {
        Ok(signals) => signals,
        Err(error) => {
            eprintln!("Couldn't register signal handlers: {error}");
            return ExitCode::FAILURE;
        },
    };

    stdout_logger::StdoutLoggerBuilder::new()
        .context("HMAP")
        .log_level(score_log::LevelFilter::Info)
        .set_as_default_logger();

    let result = match (args.monitor, args.fault) {
        (Monitor::Heartbeat, None | Some(Fault::Missing | Fault::TooFrequent)) => {
            run_heartbeat_scenario(args.fault, &signals)
        },
        (Monitor::Deadline, None | Some(Fault::TooEarly | Fault::NotStopped)) => {
            run_deadline_scenario(args.fault, &signals)
        },
        (Monitor::Logic, None | Some(Fault::InvalidTransition | Fault::UnknownState)) => {
            run_logic_scenario(args.fault, &signals)
        },
        _ => Err("The --fault does not belong to the --monitor".to_string()),
    };

    match result {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        },
    }
}
