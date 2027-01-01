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

use crate::error::ErrorCode;
use crate::log::{debug, error};
use crate::supervisor_api_client::SupervisorClient;

pub struct AliveSupervisorClient {
    /// `None` until `connect` succeeds.
    supervisor_link: Option<alive_rs::Alive>,
}

impl AliveSupervisorClient {
    /// Creates a client that is not connected.
    pub fn new() -> Self {
        Self { supervisor_link: None }
    }
}

impl SupervisorClient for AliveSupervisorClient {
    /// Connects to the launch manager alive interface.
    ///
    /// Fails with [`ErrorCode::SupervisorUnavailable`] if `IDENTIFIER` is not set.
    /// It also fails with this error if the alive interface cannot be initialized.
    fn connect(&mut self) -> Result<(), ErrorCode> {
        let Ok(identifier) = std::env::var("IDENTIFIER") else {
            error!("IDENTIFIER env not set");
            return Err(ErrorCode::SupervisorUnavailable);
        };
        debug!("ScoreSupervisorAPIClient: Creating with IDENTIFIER={}", identifier);
        match alive_rs::Alive::new(&identifier) {
            Ok(supervisor_link) => {
                self.supervisor_link = Some(supervisor_link);
                Ok(())
            },
            Err(_) => {
                error!("Failed to create supervisor_link");
                Err(ErrorCode::SupervisorUnavailable)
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
    use super::AliveSupervisorClient;
    use crate::common::TimeRange;
    use crate::error::ErrorCode;
    use crate::health_monitor::HealthMonitorBuilder;
    use crate::heartbeat::HeartbeatMonitorBuilder;
    use crate::supervisor_api_client::SupervisorClient;
    use core::time::Duration;
    use std::ffi::OsString;
    use std::sync::{Mutex, MutexGuard};

    const IDENTIFIER: &str = "IDENTIFIER";
    const INTERFACE_PATH: &str = "LCM_ALIVE_INTERFACE_PATH";

    /// Serializes the tests, which change the process environment.
    static ENV_LOCK: Mutex<()> = Mutex::new(());

    /// Restores `IDENTIFIER` and `LCM_ALIVE_INTERFACE_PATH` on drop.
    struct EnvGuard {
        identifier: Option<OsString>,
        interface_path: Option<OsString>,
        _lock: MutexGuard<'static, ()>,
    }

    impl EnvGuard {
        fn new() -> Self {
            let lock = ENV_LOCK.lock().unwrap_or_else(|poisoned| poisoned.into_inner());
            Self {
                identifier: std::env::var_os(IDENTIFIER),
                interface_path: std::env::var_os(INTERFACE_PATH),
                _lock: lock,
            }
        }
    }

    impl Drop for EnvGuard {
        fn drop(&mut self) {
            for (name, value) in [(IDENTIFIER, &self.identifier), (INTERFACE_PATH, &self.interface_path)] {
                match value {
                    Some(value) => std::env::set_var(name, value),
                    None => std::env::remove_var(name),
                }
            }
        }
    }

    fn connect_fails(client: &mut AliveSupervisorClient) -> bool {
        matches!(client.connect(), Err(ErrorCode::SupervisorUnavailable))
    }

    #[test]
    fn connect_fails_without_identifier() {
        let _env = EnvGuard::new();
        std::env::remove_var(IDENTIFIER);

        assert!(connect_fails(&mut AliveSupervisorClient::new()));
    }

    #[test]
    fn connect_fails_without_interface_path() {
        let _env = EnvGuard::new();
        std::env::set_var(IDENTIFIER, "health_monitor_test");
        std::env::remove_var(INTERFACE_PATH);

        assert!(connect_fails(&mut AliveSupervisorClient::new()));
    }

    #[test]
    fn connect_can_be_repeated_after_failure() {
        let _env = EnvGuard::new();
        std::env::remove_var(IDENTIFIER);

        let mut client = AliveSupervisorClient::new();
        assert!(connect_fails(&mut client));
        assert!(connect_fails(&mut client));
    }

    #[test]
    fn start_through_the_public_api_fails_without_identifier() {
        let _env = EnvGuard::new();
        std::env::remove_var(IDENTIFIER);

        let range = TimeRange::from_range(Duration::from_millis(100), Duration::from_millis(200)).unwrap();
        let mut health_monitor = HealthMonitorBuilder::new()
            .add_heartbeat_monitor("heartbeat_monitor", HeartbeatMonitorBuilder::new(range))
            .build()
            .unwrap();
        let _heartbeat_monitor = health_monitor.get_heartbeat_monitor("heartbeat_monitor").unwrap();

        assert!(health_monitor
            .start()
            .is_err_and(|e| e == ErrorCode::SupervisorUnavailable));
        assert!(health_monitor
            .start()
            .is_err_and(|e| e == ErrorCode::SupervisorUnavailable));
    }
}
