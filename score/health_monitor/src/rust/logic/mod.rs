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

//! Implementation of a logic monitor and its builder.

mod logic_monitor;
mod logic_state;

pub(crate) use logic_monitor::LogicEvaluationError;
pub use logic_monitor::{LogicMonitor, LogicMonitorBuilder};

// FFI bindings
pub(super) mod ffi;
