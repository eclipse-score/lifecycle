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

//! Health monitoring library.

mod common;
#[cfg(all(test, not(loom)))]
mod death_test;
mod error;
#[cfg(all(test, not(loom)))]
mod failure_log_tests;
mod ffi;
mod health_monitor;
mod log;
#[cfg(test)]
mod mock_time;
mod protected_memory;
mod supervisor_api_client;
mod tag;
mod thread_ffi;
mod worker;

pub mod deadline;
pub mod heartbeat;
pub mod logic;

pub use common::TimeRange;
pub use error::ErrorCode;
pub use health_monitor::{HealthMonitor, HealthMonitorBuilder};
pub use tag::{
    BasicDeadlineTag, BasicMonitorTag, BasicStateTag, DeadlineTag, DeadlineTagView, MonitorTag, MonitorTagView,
    StateTag, StateTagView,
};
