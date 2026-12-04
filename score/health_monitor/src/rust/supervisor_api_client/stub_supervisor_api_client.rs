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

#![allow(dead_code)]

use crate::log::warn;
use crate::supervisor_api_client::SupervisorClient;
use crate::HealthMonitorError;

/// A stub implementation of the SupervisorClient that logs alive notifications.
pub struct StubSupervisorClient;

impl StubSupervisorClient {
    pub fn new() -> Self {
        Self
    }
}

impl SupervisorClient for StubSupervisorClient {
    /// Never fails.
    fn connect(&mut self) -> Result<(), HealthMonitorError> {
        Ok(())
    }

    fn notify_alive(&self) {
        warn!("StubSupervisorAPIClient: notify_alive called");
    }
}
