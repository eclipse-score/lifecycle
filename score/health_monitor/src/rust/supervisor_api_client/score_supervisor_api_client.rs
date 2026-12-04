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

use crate::log::{debug, error};
use crate::supervisor_api_client::SupervisorClient;
use crate::HealthMonitorError;

pub struct AliveSupervisorClient {
    /// `None` until `connect` succeeds.
    supervisor_link: Option<alive_rs::Alive>,
}

// SAFETY:
// `HealthMonitor::start` creates and connects the client, then moves it to the monitoring thread.
// That thread is then its only user.
// The alive C interface does not bind its handle to the creating thread.
unsafe impl Send for AliveSupervisorClient {}

impl AliveSupervisorClient {
    /// Creates a client that is not connected.
    pub fn new() -> Self {
        Self { supervisor_link: None }
    }
}

impl SupervisorClient for AliveSupervisorClient {
    /// Connects to the launch manager alive interface.
    ///
    /// Fails with [`HealthMonitorError::SupervisorUnavailable`] if `IDENTIFIER` is not set.
    /// It also fails with this error if the alive interface cannot be initialized.
    fn connect(&mut self) -> Result<(), HealthMonitorError> {
        let Ok(identifier) = std::env::var("IDENTIFIER") else {
            error!("IDENTIFIER env not set");
            return Err(HealthMonitorError::SupervisorUnavailable);
        };
        debug!(
            "ScoreSupervisorAPIClient: Creating with IDENTIFIER={}",
            identifier.as_str()
        );
        match alive_rs::Alive::new(&identifier) {
            Ok(supervisor_link) => {
                self.supervisor_link = Some(supervisor_link);
                Ok(())
            },
            Err(_) => {
                error!("Failed to create supervisor_link");
                Err(HealthMonitorError::SupervisorUnavailable)
            },
        }
    }

    fn notify_alive(&self) {
        if let Some(supervisor_link) = &self.supervisor_link {
            supervisor_link.report_alive();
        }
    }
}

#[score_testing_macros::test_mod_with_log]
#[cfg(all(test, not(loom)))]
mod tests {
    use crate::common::TimeRange;
    use crate::heartbeat::HeartbeatMonitorBuilder;
    use crate::supervisor_api_client::score_supervisor_api_client::AliveSupervisorClient;
    use crate::supervisor_api_client::SupervisorClient;
    use crate::tag::MonitorTag;
    use crate::{HealthMonitorBuilder, HealthMonitorError};
    use core::time::Duration;
    use std::sync::{Mutex, MutexGuard};

    const IDENTIFIER: &str = "IDENTIFIER";
    const INTERFACE_PATH: &str = "LCM_ALIVE_INTERFACE_PATH";

    /// Serializes the tests, as they change the process environment.
    static ENV_LOCK: Mutex<()> = Mutex::new(());

    /// Saves the environment variables the client reads and restores them on drop.
    struct EnvGuard {
        identifier: Option<String>,
        interface_path: Option<String>,
        _lock: MutexGuard<'static, ()>,
    }

    impl EnvGuard {
        fn new() -> Self {
            let lock = ENV_LOCK.lock().unwrap_or_else(|poisoned| poisoned.into_inner());
            Self {
                identifier: std::env::var(IDENTIFIER).ok(),
                interface_path: std::env::var(INTERFACE_PATH).ok(),
                _lock: lock,
            }
        }
    }

    impl Drop for EnvGuard {
        fn drop(&mut self) {
            restore(IDENTIFIER, self.identifier.as_deref());
            restore(INTERFACE_PATH, self.interface_path.as_deref());
        }
    }

    fn restore(name: &str, value: Option<&str>) {
        match value {
            Some(value) => std::env::set_var(name, value),
            None => std::env::remove_var(name),
        }
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__fail_silent")]
    // #[record_property("TestType", "fault-injection")]
    // #[record_property("DerivationTechnique", "error-guessing")]
    // #[record_property("Description", "Check that connect returns SupervisorUnavailable when IDENTIFIER is not set.")]
    #[test]
    fn connect_fails_without_identifier() {
        let _env = EnvGuard::new();
        std::env::remove_var(IDENTIFIER);

        assert_eq!(
            AliveSupervisorClient::new().connect().err(),
            Some(HealthMonitorError::SupervisorUnavailable)
        );
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__fail_silent")]
    // #[record_property("TestType", "fault-injection")]
    // #[record_property("DerivationTechnique", "error-guessing")]
    // #[record_property("Description", "Check that connect returns SupervisorUnavailable when IDENTIFIER is set but LCM_ALIVE_INTERFACE_PATH is not.")]
    #[test]
    fn connect_fails_without_interface_path() {
        let _env = EnvGuard::new();
        std::env::set_var(IDENTIFIER, "hmon_test");
        std::env::remove_var(INTERFACE_PATH);

        assert_eq!(
            AliveSupervisorClient::new().connect().err(),
            Some(HealthMonitorError::SupervisorUnavailable)
        );
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__fail_silent")]
    // #[record_property("TestType", "fault-injection")]
    // #[record_property("DerivationTechnique", "error-guessing")]
    // #[record_property("Description", "Check that a second connect call on the same client reports the failure again.")]
    #[test]
    fn connect_can_be_repeated_after_failure() {
        let _env = EnvGuard::new();
        std::env::remove_var(IDENTIFIER);

        let mut client = AliveSupervisorClient::new();
        assert!(client.connect().is_err());
        assert_eq!(client.connect().err(), Some(HealthMonitorError::SupervisorUnavailable));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__fail_silent")]
    // #[record_property("TestType", "fault-injection")]
    // #[record_property("DerivationTechnique", "error-guessing")]
    // #[record_property("Description", "Check that start returns SupervisorUnavailable when it connects the launch manager client and IDENTIFIER is not set.")]
    #[test]
    fn start_through_the_public_api_fails_without_identifier() {
        let _env = EnvGuard::new();
        let heartbeat = MonitorTag::from("heartbeat");
        let range = TimeRange::new(Duration::from_millis(100), Duration::from_millis(200));
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_heartbeat_monitor(heartbeat, HeartbeatMonitorBuilder::new(range))
            .build()
            .unwrap();
        let _heartbeat_monitor = health_monitor.get_heartbeat_monitor(heartbeat).unwrap();
        std::env::remove_var(IDENTIFIER);

        assert_eq!(
            health_monitor.start().err(),
            Some(HealthMonitorError::SupervisorUnavailable)
        );
        assert_eq!(
            health_monitor.start().err(),
            Some(HealthMonitorError::SupervisorUnavailable)
        );
    }
}
