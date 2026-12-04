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

//! Module providing [`SupervisorClient`] implementations.
//! Currently `AliveSupervisorClient` and `StubSupervisorClient` are supported.
//! The latter is meant for testing purposes.

use crate::HealthMonitorError;

/// Connection to the supervisor, which expects an alive notification from the process each supervisor cycle.
pub trait SupervisorClient {
    /// Connects to the supervisor.
    ///
    /// Returns [`HealthMonitorError::SupervisorUnavailable`] on failure, after which a later call tries again.
    /// Call it only until one call succeeds.
    fn connect(&mut self) -> Result<(), HealthMonitorError>;

    /// Tells the supervisor that the process is alive.
    ///
    /// Call it only after `connect` succeeded, and from one thread only.
    fn notify_alive(&self);
}

// NOTE: various implementations are not mutually exclusive.

#[cfg(not(feature = "stub_supervisor_api_client"))]
pub mod score_supervisor_api_client;
#[cfg(feature = "stub_supervisor_api_client")]
pub mod stub_supervisor_api_client;
