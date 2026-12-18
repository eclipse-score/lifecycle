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

fn main_logic(
    args: &Args,
    exit_requested: &AtomicBool,
    stop_reporting: &AtomicBool,
) -> Result<(), Box<dyn std::error::Error>> {
    const DEADLINE_MONITOR: MonitorTagView<'static> = MonitorTagView::new("deadline_monitor");
    const HEARTBEAT_MONITOR: MonitorTagView<'static> = MonitorTagView::new("heartbeat_monitor");
    const LOGIC_MONITOR: MonitorTagView<'static> = MonitorTagView::new("logic_monitor");
    const DEADLINE_1: DeadlineTagView<'static> = DeadlineTagView::new("deadline_1");
    const DEADLINE_2: DeadlineTagView<'static> = DeadlineTagView::new("deadline_2");
    const IDLE: StateTagView<'static> = StateTagView::new("idle");
    const MEASURING: StateTagView<'static> = StateTagView::new("measuring");

    // Each loop iteration measures deadline_1 around the configured delay, sends one heartbeat, and moves the logic
    // monitor from "idle" to "measuring" and back.
    let deadline_builder = deadline::DeadlineMonitorBuilder::new()
        .add_deadline(
            DEADLINE_1,
            TimeRange::from_range(Duration::from_millis(50), Duration::from_millis(args.deadline_max))?,
        )
        // Not used, only shows that multiple deadlines can be added.
        .add_deadline(
            DEADLINE_2,
            TimeRange::from_range(Duration::from_millis(2), Duration::from_millis(20))?,
        );

    // The time between two heartbeats is one loop iteration, about the delay of the deadline measurement.
    let heartbeat_builder = heartbeat::HeartbeatMonitorBuilder::new(TimeRange::from_range(
        Duration::from_millis(10),
        Duration::from_millis(args.deadline_max + 100),
    )?);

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

    // Every monitor must be taken before start().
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
        // A failed transition is a supervision failure: the worker stops the alive notifications.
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
    flag::register(signal_hook::consts::SIGUSR1, Arc::clone(&stop_reporting))?;

    main_logic(&args, &exit_requested, &stop_reporting)?;

    while stop_reporting.load(Ordering::Relaxed) && !exit_requested.load(Ordering::Relaxed) {
        std::thread::sleep(Duration::from_millis(100));
    }

    Ok(())
}
