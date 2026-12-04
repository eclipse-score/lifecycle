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
#![allow(unused_imports)]
#![allow(dead_code)]
use clap::Parser;
use health_monitoring_lib::*;
use libc::{c_long, nanosleep, time_t, timespec};
use score_log::{error, info};
use signal_hook::flag;
use std::env;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::time::Duration;

const DEADLINE_MONITOR: MonitorTag = MonitorTag::new("deadline_monitor");
const HEARTBEAT_MONITOR: MonitorTag = MonitorTag::new("heartbeat_monitor");
const LOGIC_MONITOR: MonitorTag = MonitorTag::new("logic_monitor");
const DEADLINE_1: DeadlineTag = DeadlineTag::new("deadline_1");
const DEADLINE_2: DeadlineTag = DeadlineTag::new("deadline_2");
const IDLE: StateTag = StateTag::new("idle");
const MEASURING: StateTag = StateTag::new("measuring");

#[derive(Parser, Debug)]
#[command(version, about, long_about = None)]
struct Args {
    /// The app measures a deadline between 50ms and --deadline-max. You configure the delay inside this deadline measurement.
    #[arg(short, long)]
    delay: u32,

    /// Upper bound of the deadline in ms. Raise it on targets with unpredictable CPU availability.
    #[arg(short = 'm', long, default_value_t = 150, value_parser = clap::value_parser!(u64).range(50..))]
    deadline_max: u64,
}

fn interruptible_sleep(delay: timespec) {
    unsafe {
        nanosleep(&delay as *const timespec, std::ptr::null_mut());
    }
}

fn set_process_name() {
    if let Ok(val) = env::var("PROCESSIDENTIFIER") {
        let str = std::ffi::CString::new(val).expect("CString::new failed");
        #[cfg(target_os = "linux")]
        {
            unsafe {
                libc::prctl(libc::PR_SET_NAME, str.as_ptr());
            }
        }

        #[cfg(target_os = "nto")]
        {
            unsafe {
                libc::pthread_setname_np(libc::pthread_self(), str.as_ptr());
            }
        }
    }
}

/// Reports to every monitor until `exit_requested` or `stop_reporting` is set.
fn main_logic(
    args: &Args,
    exit_requested: &AtomicBool,
    stop_reporting: &AtomicBool,
) -> Result<(), Box<dyn std::error::Error>> {
    // Each loop iteration measures deadline_1 around the configured delay and sends one heartbeat.
    // It also moves the logic monitor from "idle" to "measuring" and back.
    let deadline_builder = deadline::DeadlineMonitorBuilder::new()
        .add_deadline(
            DEADLINE_1,
            TimeRange::new(Duration::from_millis(50), Duration::from_millis(args.deadline_max)),
        )
        // The loop does not use deadline_2.
        // It only shows that a monitor can have more than one deadline.
        .add_deadline(
            DEADLINE_2,
            TimeRange::new(Duration::from_millis(2), Duration::from_millis(20)),
        );

    // The time between two heartbeats is one loop iteration, about the delay of the deadline measurement.
    let heartbeat_builder = heartbeat::HeartbeatMonitorBuilder::new(TimeRange::new(
        Duration::from_millis(10),
        Duration::from_millis(args.deadline_max + 100),
    ));

    let logic_builder = logic::LogicMonitorBuilder::new(IDLE)
        .add_state(IDLE, &[MEASURING])
        .add_state(MEASURING, &[IDLE]);

    // The internal processing cycle is well below the heartbeat period, so no cycle sees two heartbeats.
    let mut hm = HealthMonitorBuilder::new()
        .add_deadline_monitor(DEADLINE_MONITOR, deadline_builder)
        .add_heartbeat_monitor(HEARTBEAT_MONITOR, heartbeat_builder)
        .add_logic_monitor(LOGIC_MONITOR, logic_builder)
        .with_internal_processing_cycle(Duration::from_millis(10))
        .with_supervisor_api_cycle(Duration::from_millis(50))
        .build()?;

    // start() fails if a monitor is not taken.
    let deadline_monitor = hm.get_deadline_monitor(DEADLINE_MONITOR)?;
    let heartbeat_monitor = hm.get_heartbeat_monitor(HEARTBEAT_MONITOR)?;
    let logic_monitor = hm.get_logic_monitor(LOGIC_MONITOR)?;
    let mut deadline = deadline_monitor.get_deadline(DEADLINE_1)?;

    hm.start()?;

    if !lifecycle_client_rs::report_running() {
        error!("Rust app FAILED to report execution state!");
        return Err("Failed to report execution state".into());
    }

    while !exit_requested.load(Ordering::Relaxed) && !stop_reporting.load(Ordering::Relaxed) {
        // A failed transition is a supervision failure.
        // Then the worker stops the alive notifications.
        let _ = logic_monitor.transition(MEASURING);
        {
            // The handle stops the deadline when it goes out of scope.
            let _deadline_guard = deadline.start();
            std::thread::sleep(Duration::from_millis(args.delay.into()));
        }
        let _ = logic_monitor.transition(IDLE);
        heartbeat_monitor.heartbeat();
    }

    Ok(())
}

fn main() -> Result<(), Box<dyn std::error::Error>> {
    use stdout_logger;
    stdout_logger::StdoutLoggerBuilder::new().set_as_default_logger();

    set_process_name();

    let args = Args::parse();
    let exit_requested = Arc::new(AtomicBool::new(false));
    let stop_reporting = Arc::new(AtomicBool::new(false));
    flag::register(signal_hook::consts::SIGINT, Arc::clone(&exit_requested))?;
    flag::register(signal_hook::consts::SIGTERM, Arc::clone(&exit_requested))?;
    // SIGUSR1 stops the reporting, so the health monitor stops the alive notifications.
    flag::register(signal_hook::consts::SIGUSR1, Arc::clone(&stop_reporting))?;

    main_logic(&args, &exit_requested, &stop_reporting)?;

    // After SIGUSR1, stay alive without a health monitor until the launch manager reacts.
    while stop_reporting.load(Ordering::Relaxed) && !exit_requested.load(Ordering::Relaxed) {
        std::thread::sleep(Duration::from_millis(100));
    }

    Ok(())
}
