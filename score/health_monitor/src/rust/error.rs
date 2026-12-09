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

//! Error codes of the health monitor API.

use crate::log::ScoreDebug;

/// Error codes of the health monitor API.
///
/// The values and messages match the C++ `score::health_monitor::ErrorCode`.
#[repr(u32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash, ScoreDebug)]
pub enum ErrorCode {
    /// No monitor or deadline has this tag.
    UnknownTag = 1,
    /// The monitor or deadline with this tag was already returned once.
    AlreadyTaken,
    /// `start()` found a monitor that the application did not take.
    NotTaken,
    /// The health monitor runs, so monitors can no longer be taken or started.
    AlreadyStarted,
    /// The builder has no monitor.
    NoMonitors,
    /// An argument or a configuration value is not valid.
    InvalidArgument,
    /// The deadline already has a handle.
    ///
    /// Safe Rust never returns this code.
    /// A [`DeadlineHandle`](crate::deadline::DeadlineHandle) borrows the running deadline.
    /// The deadline cannot start again until the caller drops the handle.
    DeadlineRunning,
    /// The deadline missed its range earlier, so it cannot start again.
    DeadlineFailed,
    /// The current state does not allow this transition.
    InvalidTransition,
    /// An earlier invalid transition put the logic monitor in a failed state.
    InvalidState,
    /// The health monitor cannot connect to its supervisor.
    SupervisorUnavailable = 11,
}

impl ErrorCode {
    /// Message of this error code.
    pub const fn message(self) -> &'static str {
        match self {
            ErrorCode::UnknownTag => "Unknown tag",
            ErrorCode::AlreadyTaken => "Already taken",
            ErrorCode::NotTaken => "Monitor not taken",
            ErrorCode::AlreadyStarted => "Health monitor already started",
            ErrorCode::NoMonitors => "No monitors",
            ErrorCode::InvalidArgument => "Invalid argument",
            ErrorCode::DeadlineRunning => "Deadline already running",
            ErrorCode::DeadlineFailed => "Deadline failed",
            ErrorCode::InvalidTransition => "Invalid transition",
            ErrorCode::InvalidState => "Invalid state",
            ErrorCode::SupervisorUnavailable => "Supervisor unavailable",
        }
    }
}

impl core::fmt::Display for ErrorCode {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        f.write_str(self.message())
    }
}

impl core::error::Error for ErrorCode {}

#[cfg(all(test, not(loom)))]
mod tests {
    use crate::error::ErrorCode;

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_no_monitor, comp_req__health_monitor__monitor_once, comp_req__health_monitor__dl_failed_reuse, comp_req__health_monitor__lg_invalid_trans, comp_req__health_monitor__lg_unknown_state, comp_req__health_monitor__fail_silent")]
    // #[record_property("TestType", "interface-test")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that every error code has its fixed integer value.")]
    #[test]
    fn error_code_integer_values_are_stable() {
        assert_eq!(ErrorCode::UnknownTag as u32, 1);
        assert_eq!(ErrorCode::AlreadyTaken as u32, 2);
        assert_eq!(ErrorCode::NotTaken as u32, 3);
        assert_eq!(ErrorCode::AlreadyStarted as u32, 4);
        assert_eq!(ErrorCode::NoMonitors as u32, 5);
        assert_eq!(ErrorCode::InvalidArgument as u32, 6);
        assert_eq!(ErrorCode::DeadlineRunning as u32, 7);
        assert_eq!(ErrorCode::DeadlineFailed as u32, 8);
        assert_eq!(ErrorCode::InvalidTransition as u32, 9);
        assert_eq!(ErrorCode::InvalidState as u32, 10);
        assert_eq!(ErrorCode::SupervisorUnavailable as u32, 11);
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_no_monitor, comp_req__health_monitor__monitor_once, comp_req__health_monitor__dl_failed_reuse, comp_req__health_monitor__lg_invalid_trans, comp_req__health_monitor__lg_unknown_state, comp_req__health_monitor__fail_silent")]
    // #[record_property("TestType", "interface-test")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that every error code returns its message.")]
    #[test]
    fn error_code_message_for_every_code() {
        assert_eq!(ErrorCode::UnknownTag.message(), "Unknown tag");
        assert_eq!(ErrorCode::AlreadyTaken.message(), "Already taken");
        assert_eq!(ErrorCode::NotTaken.message(), "Monitor not taken");
        assert_eq!(ErrorCode::AlreadyStarted.message(), "Health monitor already started");
        assert_eq!(ErrorCode::NoMonitors.message(), "No monitors");
        assert_eq!(ErrorCode::InvalidArgument.message(), "Invalid argument");
        assert_eq!(ErrorCode::DeadlineRunning.message(), "Deadline already running");
        assert_eq!(ErrorCode::DeadlineFailed.message(), "Deadline failed");
        assert_eq!(ErrorCode::InvalidTransition.message(), "Invalid transition");
        assert_eq!(ErrorCode::InvalidState.message(), "Invalid state");
        assert_eq!(ErrorCode::SupervisorUnavailable.message(), "Supervisor unavailable");
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_no_monitor, comp_req__health_monitor__monitor_once, comp_req__health_monitor__dl_failed_reuse, comp_req__health_monitor__lg_invalid_trans, comp_req__health_monitor__lg_unknown_state")]
    // #[record_property("TestType", "interface-test")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that an error code displays as its message.")]
    #[test]
    fn error_code_display_is_message() {
        assert_eq!(ErrorCode::NotTaken.to_string(), "Monitor not taken");
        assert_eq!(ErrorCode::InvalidArgument.to_string(), "Invalid argument");
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_no_monitor, comp_req__health_monitor__monitor_once, comp_req__health_monitor__dl_failed_reuse, comp_req__health_monitor__lg_invalid_trans, comp_req__health_monitor__lg_unknown_state")]
    // #[record_property("TestType", "interface-test")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that an error code is usable as a core error with its message and no source.")]
    #[test]
    fn error_code_is_an_error() {
        let error: &dyn core::error::Error = &ErrorCode::AlreadyStarted;
        assert_eq!(error.to_string(), "Health monitor already started");
        assert!(error.source().is_none());
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_no_monitor, comp_req__health_monitor__monitor_once, comp_req__health_monitor__dl_failed_reuse, comp_req__health_monitor__lg_invalid_trans, comp_req__health_monitor__lg_unknown_state")]
    // #[record_property("TestType", "interface-test")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that error codes compare equal by value and unequal across values.")]
    #[test]
    fn error_codes_of_different_values_are_unequal() {
        assert_eq!(ErrorCode::NoMonitors, ErrorCode::NoMonitors);
        assert_ne!(ErrorCode::NoMonitors, ErrorCode::NotTaken);
    }
}
