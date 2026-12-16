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

// Health Monitor test application; the scenarios are in scenarios.rs.
//
// Usage: hm_app_rust --monitor=heartbeat [--fault=missing|too_frequent]
//        hm_app_rust --monitor=deadline [--fault=too_early|not_stopped]
//        hm_app_rust --monitor=logic [--fault=invalid_transition|unknown_state]
//
// SIGUSR1: violate the supervision once, as --fault selects.
// SIGTERM, SIGINT: end the application.
// `<PROCESSIDENTIFIER>.pid` holds the PID once the application reports Running.
// `<PROCESSIDENTIFIER>.exited` appears only on SIGTERM or SIGINT, so a killed application leaves none.
// hm_app.cpp does the same in C++; keep both in sync.

mod scenarios;

use clap::{Parser, ValueEnum};
use signal_hook::consts::{SIGINT, SIGTERM, SIGUSR1};
use std::process::ExitCode;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::time::{Duration, Instant};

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

struct Harness {
    exit_requested: Arc<AtomicBool>,
    fault_requested: Arc<AtomicBool>,
}

impl Harness {
    fn register_signals() -> std::io::Result<Self> {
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

    fn take_fault_request(&self) -> bool {
        self.fault_requested.swap(false, Ordering::Relaxed)
    }

    fn sleep_unless_exit_requested(&self, duration: Duration) {
        let end = Instant::now() + duration;
        while !self.exit_requested() {
            let left = end.saturating_duration_since(Instant::now());
            if left.is_zero() {
                break;
            }
            // sleep() resumes after a signal, so sleep in short slices.
            // They keep the reaction to SIGTERM well within `shutdown_timeout_ms` in config.json.
            std::thread::sleep(left.min(Duration::from_millis(50)));
        }
    }

    fn report_running(&self) -> Result<(), String> {
        if !lifecycle_client_rs::report_running() {
            return Err("Couldn't report Running".to_string());
        }
        write_pid_to_file(".pid")
    }

    fn report_exited(&self) -> Result<(), String> {
        write_pid_to_file(".exited")
    }
}

// Writes a temporary file and renames it, so the test never reads a partial file.
fn write_pid_to_file(suffix: &str) -> Result<(), String> {
    let identifier = std::env::var("PROCESSIDENTIFIER").map_err(|_| "PROCESSIDENTIFIER is not set".to_string())?;
    let file = format!("{identifier}{suffix}");
    let temporary_file = format!("{file}.tmp");
    std::fs::write(&temporary_file, format!("{}\n", std::process::id()))
        .map_err(|error| format!("Couldn't write {temporary_file}: {error}"))?;
    std::fs::rename(&temporary_file, &file)
        .map_err(|error| format!("Couldn't rename {temporary_file} to {file}: {error}"))
}

fn main() -> ExitCode {
    let args = Args::parse();
    let harness = match Harness::register_signals() {
        Ok(harness) => harness,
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
            scenarios::run_heartbeat_scenario(args.fault, &harness)
        },
        (Monitor::Deadline, None | Some(Fault::TooEarly | Fault::NotStopped)) => {
            scenarios::run_deadline_scenario(args.fault, &harness)
        },
        (Monitor::Logic, None | Some(Fault::InvalidTransition | Fault::UnknownState)) => {
            scenarios::run_logic_scenario(args.fault, &harness)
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
