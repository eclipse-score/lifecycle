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
use crate::deadline::ffi::DeadlineMonitorCpp;
use crate::deadline::DeadlineMonitorBuilder;
use crate::health_monitor::{HealthMonitor, HealthMonitorBuilder, HealthMonitorError};
use crate::heartbeat::HeartbeatMonitorBuilder;
use crate::logic::LogicMonitorBuilder;
use crate::tag::MonitorTag;
use crate::thread_ffi::ThreadParametersCpp;
use core::mem::ManuallyDrop;
use core::ops::{Deref, DerefMut};
use core::time::Duration;
use score_log::ScoreDebug;

pub type FFIHandle = *mut core::ffi::c_void;

/// FFI return codes.
///
/// Codes 1 to 11 are the values of [`HealthMonitorError`] and of the C++ `ErrorCode`, where the error exists in Rust.
/// `Success` and `NullParameter` exist only in the C interface.
#[repr(u8)]
#[allow(dead_code)]
#[derive(PartialEq, Eq, Debug, ScoreDebug)]
pub enum FFICode {
    Success = 0,
    UnknownTag = 1,
    AlreadyTaken = 2,
    NotTaken = 3,
    AlreadyStarted = 4,
    NoMonitors = 5,
    InvalidArgument = 6,
    DeadlineFailed = 8,
    InvalidTransition = 9,
    InvalidState = 10,
    SupervisorUnavailable = 11,
    NullParameter = 12,
}

impl From<HealthMonitorError> for FFICode {
    fn from(value: HealthMonitorError) -> Self {
        match value {
            HealthMonitorError::UnknownTag => FFICode::UnknownTag,
            HealthMonitorError::AlreadyTaken => FFICode::AlreadyTaken,
            HealthMonitorError::NotTaken => FFICode::NotTaken,
            HealthMonitorError::AlreadyStarted => FFICode::AlreadyStarted,
            HealthMonitorError::NoMonitors => FFICode::NoMonitors,
            HealthMonitorError::InvalidArgument => FFICode::InvalidArgument,
            HealthMonitorError::DeadlineFailed => FFICode::DeadlineFailed,
            HealthMonitorError::InvalidTransition => FFICode::InvalidTransition,
            HealthMonitorError::InvalidState => FFICode::InvalidState,
            HealthMonitorError::SupervisorUnavailable => FFICode::SupervisorUnavailable,
        }
    }
}

/// A wrapper to represent borrowed data over FFI boundary without taking ownership.
pub struct FFIBorrowed<T> {
    data: ManuallyDrop<T>,
}

impl<T> FFIBorrowed<T> {
    pub fn new(data: T) -> Self {
        Self {
            data: ManuallyDrop::new(data),
        }
    }
}

impl<T: Deref> Deref for FFIBorrowed<T> {
    type Target = T;

    fn deref(&self) -> &Self::Target {
        &self.data
    }
}

impl<T: DerefMut> DerefMut for FFIBorrowed<T> {
    fn deref_mut(&mut self) -> &mut Self::Target {
        &mut self.data
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn health_monitor_builder_create(health_monitor_builder_handle_out: *mut FFIHandle) -> FFICode {
    if health_monitor_builder_handle_out.is_null() {
        return FFICode::NullParameter;
    }

    let health_monitor_builder = HealthMonitorBuilder::new();
    // SAFETY:
    // `health_monitor_builder_handle_out` was checked for null above.
    // The caller guarantees that it points to writable storage for one `FFIHandle`.
    unsafe {
        *health_monitor_builder_handle_out = Box::into_raw(Box::new(health_monitor_builder)).cast();
    }

    FFICode::Success
}

#[unsafe(no_mangle)]
pub extern "C" fn health_monitor_builder_destroy(health_monitor_builder_handle: FFIHandle) -> FFICode {
    if health_monitor_builder_handle.is_null() {
        return FFICode::NullParameter;
    }

    // SAFETY:
    // Validity of the pointer is ensured.
    // It is assumed that the pointer was created by a call to `health_monitor_builder_create`.
    // It is assumed that the pointer was not consumed by a call to `health_monitor_builder_build`.
    unsafe {
        let _ = Box::from_raw(health_monitor_builder_handle as *mut HealthMonitorBuilder);
    }

    FFICode::Success
}

#[unsafe(no_mangle)]
pub extern "C" fn health_monitor_builder_build(
    health_monitor_builder_handle: FFIHandle,
    supervisor_cycle_ms: *const u64,
    internal_cycle_ms: *const u64,
    thread_parameters_handle: FFIHandle,
    health_monitor_handle_out: *mut FFIHandle,
) -> FFICode {
    if health_monitor_builder_handle.is_null() || health_monitor_handle_out.is_null() {
        return FFICode::NullParameter;
    }

    // SAFETY:
    // Validity of the pointer is ensured.
    // It is assumed that the pointer was created by a call to `health_monitor_builder_create`.
    // It is assumed that the pointer was not consumed by a call to `health_monitor_builder_destroy`.
    let mut health_monitor_builder =
        unsafe { Box::from_raw(health_monitor_builder_handle as *mut HealthMonitorBuilder) };

    // `supervisor_cycle_ms` and `internal_cycle_ms` are optional: a null pointer leaves the value unset.
    if !internal_cycle_ms.is_null() {
        // SAFETY:
        // `internal_cycle_ms` is not null (checked by the condition).
        // The caller passes a pointer to an initialized `u64` that stays valid for the duration of this call.
        let internal_cycle_ms = Duration::from_millis(unsafe { *internal_cycle_ms });
        health_monitor_builder.with_internal_processing_cycle_internal(internal_cycle_ms);
    }
    if !supervisor_cycle_ms.is_null() {
        // SAFETY:
        // `supervisor_cycle_ms` is not null (checked by the condition).
        // The caller passes a pointer to an initialized `u64` that stays valid for the duration of this call.
        let supervisor_cycle_ms = Duration::from_millis(unsafe { *supervisor_cycle_ms });
        health_monitor_builder.with_supervisor_api_cycle_internal(supervisor_cycle_ms);
    }

    if !thread_parameters_handle.is_null() {
        // SAFETY:
        // `thread_parameters_handle` is not null (checked by the condition).
        // It is assumed that the pointer was created by a call to `thread_parameters_create`.
        // It is assumed that the pointer was not consumed by a call to `thread_parameters_destroy`.
        // Ownership moves here: the handle is consumed by this call.
        let thread_parameters = unsafe { Box::from_raw(thread_parameters_handle as *mut ThreadParametersCpp) };
        health_monitor_builder.thread_parameters_internal(thread_parameters.build());
    }

    // Build instance.
    match health_monitor_builder.build() {
        Ok(health_monitor) => {
            // SAFETY:
            // `health_monitor_handle_out` was checked for null above.
            // The caller guarantees that it points to writable storage for one `FFIHandle`.
            unsafe {
                *health_monitor_handle_out = Box::into_raw(Box::new(health_monitor)).cast();
            }
            FFICode::Success
        },
        Err(e) => e.into(),
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn health_monitor_builder_add_deadline_monitor(
    health_monitor_builder_handle: FFIHandle,
    monitor_tag: *const MonitorTag,
    deadline_monitor_builder_handle: FFIHandle,
) -> FFICode {
    if health_monitor_builder_handle.is_null() || monitor_tag.is_null() || deadline_monitor_builder_handle.is_null() {
        return FFICode::NullParameter;
    }

    // SAFETY:
    // Validity of the pointer is ensured.
    // `MonitorTag` type must be compatible between C++ and Rust.
    // The tag text is valid UTF-8 and lives for the program run.
    let monitor_tag = unsafe { *monitor_tag };

    // SAFETY:
    // Validity of this pointer is ensured.
    // It is assumed that the pointer was created by a call to `deadline_monitor_builder_create`.
    // It is assumed that the pointer was not consumed by a call to `deadline_monitor_builder_destroy`.
    let deadline_monitor_builder =
        unsafe { Box::from_raw(deadline_monitor_builder_handle as *mut DeadlineMonitorBuilder) };

    // SAFETY:
    // Validity of the pointer is ensured.
    // It is assumed that the pointer was created by a call to `health_monitor_builder_create`.
    // It is assumed that the pointer was not consumed by calls to `health_monitor_builder_destroy` or `health_monitor_builder_build`.
    let mut health_monitor_builder =
        FFIBorrowed::new(unsafe { Box::from_raw(health_monitor_builder_handle as *mut HealthMonitorBuilder) });

    health_monitor_builder.add_deadline_monitor_internal(monitor_tag, *deadline_monitor_builder);

    FFICode::Success
}

#[unsafe(no_mangle)]
pub extern "C" fn health_monitor_builder_add_heartbeat_monitor(
    health_monitor_builder_handle: FFIHandle,
    monitor_tag: *const MonitorTag,
    heartbeat_monitor_builder_handle: FFIHandle,
) -> FFICode {
    if health_monitor_builder_handle.is_null() || monitor_tag.is_null() || heartbeat_monitor_builder_handle.is_null() {
        return FFICode::NullParameter;
    }

    // SAFETY:
    // Validity of the pointer is ensured.
    // `MonitorTag` type must be compatible between C++ and Rust.
    // The tag text is valid UTF-8 and lives for the program run.
    let monitor_tag = unsafe { *monitor_tag };

    // SAFETY:
    // Validity of this pointer is ensured.
    // It is assumed that the pointer was created by a call to `heartbeat_monitor_builder_create`.
    // It is assumed that the pointer was not consumed by a call to `heartbeat_monitor_builder_destroy`.
    let heartbeat_monitor_builder =
        unsafe { Box::from_raw(heartbeat_monitor_builder_handle as *mut HeartbeatMonitorBuilder) };

    // SAFETY:
    // Validity of the pointer is ensured.
    // It is assumed that the pointer was created by a call to `health_monitor_builder_create`.
    // It is assumed that the pointer was not consumed by calls to `health_monitor_builder_destroy` or `health_monitor_builder_build`.
    let mut health_monitor_builder =
        FFIBorrowed::new(unsafe { Box::from_raw(health_monitor_builder_handle as *mut HealthMonitorBuilder) });

    health_monitor_builder.add_heartbeat_monitor_internal(monitor_tag, *heartbeat_monitor_builder);

    FFICode::Success
}

#[unsafe(no_mangle)]
pub extern "C" fn health_monitor_builder_add_logic_monitor(
    health_monitor_builder_handle: FFIHandle,
    monitor_tag: *const MonitorTag,
    logic_monitor_builder_handle: FFIHandle,
) -> FFICode {
    if health_monitor_builder_handle.is_null() || monitor_tag.is_null() || logic_monitor_builder_handle.is_null() {
        return FFICode::NullParameter;
    }

    // SAFETY:
    // Validity of the pointer is ensured.
    // `MonitorTag` type must be compatible between C++ and Rust.
    // The tag text is valid UTF-8 and lives for the program run.
    let monitor_tag = unsafe { *monitor_tag };

    // SAFETY:
    // Validity of this pointer is ensured.
    // It is assumed that the pointer was created by a call to `logic_monitor_builder_create`.
    // It is assumed that the pointer was not consumed by a call to `logic_monitor_builder_destroy`.
    let logic_monitor_builder = unsafe { Box::from_raw(logic_monitor_builder_handle as *mut LogicMonitorBuilder) };

    // SAFETY:
    // Validity of the pointer is ensured.
    // It is assumed that the pointer was created by a call to `health_monitor_builder_create`.
    // It is assumed that the pointer was not consumed by calls to `health_monitor_builder_destroy` or `health_monitor_builder_build`.
    let mut health_monitor_builder =
        FFIBorrowed::new(unsafe { Box::from_raw(health_monitor_builder_handle as *mut HealthMonitorBuilder) });

    health_monitor_builder.add_logic_monitor_internal(monitor_tag, *logic_monitor_builder);

    FFICode::Success
}

#[unsafe(no_mangle)]
pub extern "C" fn health_monitor_get_deadline_monitor(
    health_monitor_handle: FFIHandle,
    monitor_tag: *const MonitorTag,
    deadline_monitor_handle_out: *mut FFIHandle,
) -> FFICode {
    if health_monitor_handle.is_null() || monitor_tag.is_null() || deadline_monitor_handle_out.is_null() {
        return FFICode::NullParameter;
    }

    // SAFETY:
    // Validity of the pointer is ensured.
    // `MonitorTag` type must be compatible between C++ and Rust.
    // The tag text is valid UTF-8 and lives for the program run.
    let monitor_tag = unsafe { *monitor_tag };

    // SAFETY:
    // Validity of the pointer is ensured.
    // It is assumed that the pointer was created by a call to `health_monitor_builder_build`.
    // It is assumed that the pointer was not consumed by a call to `health_monitor_destroy`.
    let mut health_monitor = FFIBorrowed::new(unsafe { Box::from_raw(health_monitor_handle as *mut HealthMonitor) });

    match health_monitor.get_deadline_monitor(monitor_tag) {
        Ok(deadline_monitor) => {
            // SAFETY:
            // `deadline_monitor_handle_out` was checked for null above.
            // The caller guarantees that it points to writable storage for one `FFIHandle`.
            unsafe {
                *deadline_monitor_handle_out =
                    Box::into_raw(Box::new(DeadlineMonitorCpp::new(deadline_monitor))).cast();
            }
            FFICode::Success
        },
        Err(e) => e.into(),
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn health_monitor_get_heartbeat_monitor(
    health_monitor_handle: FFIHandle,
    monitor_tag: *const MonitorTag,
    heartbeat_monitor_handle_out: *mut FFIHandle,
) -> FFICode {
    if health_monitor_handle.is_null() || monitor_tag.is_null() || heartbeat_monitor_handle_out.is_null() {
        return FFICode::NullParameter;
    }

    // SAFETY:
    // Validity of the pointer is ensured.
    // `MonitorTag` type must be compatible between C++ and Rust.
    // The tag text is valid UTF-8 and lives for the program run.
    let monitor_tag = unsafe { *monitor_tag };

    // SAFETY:
    // Validity of the pointer is ensured.
    // It is assumed that the pointer was created by a call to `health_monitor_builder_build`.
    // It is assumed that the pointer was not consumed by a call to `health_monitor_destroy`.
    let mut health_monitor = FFIBorrowed::new(unsafe { Box::from_raw(health_monitor_handle as *mut HealthMonitor) });

    match health_monitor.get_heartbeat_monitor(monitor_tag) {
        Ok(heartbeat_monitor) => {
            // SAFETY:
            // `heartbeat_monitor_handle_out` was checked for null above.
            // The caller guarantees that it points to writable storage for one `FFIHandle`.
            unsafe {
                *heartbeat_monitor_handle_out = Box::into_raw(Box::new(heartbeat_monitor)).cast();
            }
            FFICode::Success
        },
        Err(e) => e.into(),
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn health_monitor_get_logic_monitor(
    health_monitor_handle: FFIHandle,
    monitor_tag: *const MonitorTag,
    logic_monitor_handle_out: *mut FFIHandle,
) -> FFICode {
    if health_monitor_handle.is_null() || monitor_tag.is_null() || logic_monitor_handle_out.is_null() {
        return FFICode::NullParameter;
    }

    // SAFETY:
    // Validity of the pointer is ensured.
    // `MonitorTag` type must be compatible between C++ and Rust.
    // The tag text is valid UTF-8 and lives for the program run.
    let monitor_tag = unsafe { *monitor_tag };

    // SAFETY:
    // Validity of the pointer is ensured.
    // It is assumed that the pointer was created by a call to `health_monitor_builder_build`.
    // It is assumed that the pointer was not consumed by a call to `health_monitor_destroy`.
    let mut health_monitor = FFIBorrowed::new(unsafe { Box::from_raw(health_monitor_handle as *mut HealthMonitor) });

    match health_monitor.get_logic_monitor(monitor_tag) {
        Ok(logic_monitor) => {
            // SAFETY:
            // `logic_monitor_handle_out` was checked for null above.
            // The caller guarantees that it points to writable storage for one `FFIHandle`.
            unsafe {
                *logic_monitor_handle_out = Box::into_raw(Box::new(logic_monitor)).cast();
            }
            FFICode::Success
        },
        Err(e) => e.into(),
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn health_monitor_start(health_monitor_handle: FFIHandle) -> FFICode {
    if health_monitor_handle.is_null() {
        return FFICode::NullParameter;
    }

    // SAFETY:
    // Validity of the pointer is ensured.
    // It is assumed that the pointer was created by a call to `health_monitor_builder_build`.
    // It is assumed that the pointer was not consumed by a call to `health_monitor_destroy`.
    let mut health_monitor = FFIBorrowed::new(unsafe { Box::from_raw(health_monitor_handle as *mut HealthMonitor) });

    // Start monitoring logic.
    match health_monitor.start() {
        Ok(()) => FFICode::Success,
        Err(error) => error.into(),
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn health_monitor_destroy(health_monitor_handle: FFIHandle) -> FFICode {
    if health_monitor_handle.is_null() {
        return FFICode::NullParameter;
    }

    // SAFETY:
    // Validity of the pointer is ensured.
    // It is assumed that the pointer was created by a call to `health_monitor_builder_build`.
    unsafe {
        let _ = Box::from_raw(health_monitor_handle as *mut HealthMonitor);
    }

    FFICode::Success
}

#[score_testing_macros::test_mod_with_log]
#[cfg(all(test, not(loom)))]
mod tests {
    use crate::deadline::ffi::{
        deadline_monitor_builder_add_deadline, deadline_monitor_builder_create, deadline_monitor_builder_destroy,
        deadline_monitor_destroy,
    };
    use crate::ffi::{
        health_monitor_builder_add_deadline_monitor, health_monitor_builder_add_heartbeat_monitor,
        health_monitor_builder_add_logic_monitor, health_monitor_builder_build, health_monitor_builder_create,
        health_monitor_builder_destroy, health_monitor_destroy, health_monitor_get_deadline_monitor,
        health_monitor_get_heartbeat_monitor, health_monitor_get_logic_monitor, health_monitor_start, FFICode,
        FFIHandle,
    };
    use crate::health_monitor::HealthMonitorError;
    use crate::heartbeat::ffi::{
        heartbeat_monitor_builder_create, heartbeat_monitor_builder_destroy, heartbeat_monitor_destroy,
    };
    use crate::logic::ffi::{
        logic_monitor_builder_add_state, logic_monitor_builder_create, logic_monitor_builder_destroy,
        logic_monitor_destroy,
    };
    use crate::tag::{DeadlineTag, MonitorTag, StateTag};
    use crate::thread_ffi::thread_parameters_create;
    use core::ptr::null_mut;

    fn def_logic_monitor_builder() -> FFIHandle {
        let mut logic_monitor_builder_handle = null_mut();
        let state1 = StateTag::from("state1");
        let state2 = StateTag::from("state2");
        let _ = logic_monitor_builder_create(
            &state1 as *const StateTag,
            &mut logic_monitor_builder_handle as *mut FFIHandle,
        );

        let _ = logic_monitor_builder_add_state(
            logic_monitor_builder_handle,
            &state1 as *const StateTag,
            [state2].as_ptr(),
            1,
        );
        let _ =
            logic_monitor_builder_add_state(logic_monitor_builder_handle, &state2 as *const StateTag, [].as_ptr(), 0);

        logic_monitor_builder_handle
    }

    /// A deadline monitor needs at least one deadline.
    fn add_test_deadline(deadline_monitor_builder_handle: FFIHandle) {
        const DEADLINE_TAG: DeadlineTag = DeadlineTag::new("deadline");
        let result = deadline_monitor_builder_add_deadline(
            deadline_monitor_builder_handle,
            &DEADLINE_TAG as *const DeadlineTag,
            0,
            100,
        );
        assert_eq!(result, FFICode::Success);
    }

    #[test]
    fn health_monitor_builder_create_succeeds() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();

        let health_monitor_builder_create_result =
            health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        assert!(!health_monitor_builder_handle.is_null());
        assert_eq!(health_monitor_builder_create_result, FFICode::Success);

        // Clean-up.
        // NOTE: `health_monitor_builder_destroy` positive path is already tested here.
        let health_monitor_builder_destroy_result = health_monitor_builder_destroy(health_monitor_builder_handle);
        assert_eq!(health_monitor_builder_destroy_result, FFICode::Success);
    }

    #[test]
    fn health_monitor_builder_create_null_handle() {
        let health_monitor_builder_create_result = health_monitor_builder_create(null_mut());
        assert_eq!(health_monitor_builder_create_result, FFICode::NullParameter);
    }

    #[test]
    fn health_monitor_builder_destroy_null_handle() {
        let health_monitor_builder_destroy_result = health_monitor_builder_destroy(null_mut());
        assert_eq!(health_monitor_builder_destroy_result, FFICode::NullParameter);
    }

    #[test]
    fn health_monitor_builder_build_succeeds() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut deadline_monitor_builder_handle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let _ = deadline_monitor_builder_create(&mut deadline_monitor_builder_handle as *mut FFIHandle);
        add_test_deadline(deadline_monitor_builder_handle);
        let _ = health_monitor_builder_add_deadline_monitor(
            health_monitor_builder_handle,
            &deadline_monitor_tag as *const MonitorTag,
            deadline_monitor_builder_handle,
        );

        let health_monitor_builder_build_result = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );
        assert!(!health_monitor_handle.is_null());
        assert_eq!(health_monitor_builder_build_result, FFICode::Success);

        // Clean-up.
        // NOTE: `health_monitor_destroy` positive path is already tested here.
        let health_monitor_destroy_result = health_monitor_destroy(health_monitor_handle);
        assert_eq!(health_monitor_destroy_result, FFICode::Success);
    }

    #[test]
    fn health_monitor_builder_build_valid_cycle_intervals_succeeds() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut deadline_monitor_builder_handle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let _ = deadline_monitor_builder_create(&mut deadline_monitor_builder_handle as *mut FFIHandle);
        add_test_deadline(deadline_monitor_builder_handle);
        let _ = health_monitor_builder_add_deadline_monitor(
            health_monitor_builder_handle,
            &deadline_monitor_tag as *const MonitorTag,
            deadline_monitor_builder_handle,
        );

        let supervisor_cycle_ms = 200u64;
        let internal_cycle_ms = 100u64;
        let health_monitor_builder_build_result = health_monitor_builder_build(
            health_monitor_builder_handle,
            &supervisor_cycle_ms as *const _,
            &internal_cycle_ms as *const _,
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );
        assert!(!health_monitor_handle.is_null());
        assert_eq!(health_monitor_builder_build_result, FFICode::Success);

        // Clean-up.
        // NOTE: `health_monitor_destroy` positive path is already tested here.
        let health_monitor_destroy_result = health_monitor_destroy(health_monitor_handle);
        assert_eq!(health_monitor_destroy_result, FFICode::Success);
    }

    #[test]
    fn health_monitor_builder_build_invalid_cycle_intervals() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);

        let supervisor_cycle_ms = 123u64;
        let internal_cycle_ms = 100u64;
        let health_monitor_builder_build_result = health_monitor_builder_build(
            health_monitor_builder_handle,
            &supervisor_cycle_ms as *const _,
            &internal_cycle_ms as *const _,
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );
        assert!(health_monitor_handle.is_null());
        assert_eq!(health_monitor_builder_build_result, FFICode::InvalidArgument);

        // Clean-up not needed - health monitor builder was already consumed by the `build`.
    }

    #[test]
    fn health_monitor_builder_build_no_monitors() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);

        let health_monitor_builder_build_result = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );
        assert_eq!(health_monitor_builder_build_result, FFICode::NoMonitors);

        // Clean-up not needed - health monitor builder was already consumed by the `build`.
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that a heartbeat and a logic monitor with one tag are accepted by add and fail the build with InvalidArgument.")]
    #[test]
    fn health_monitor_builder_build_repeated_monitor_tag() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut heartbeat_monitor_builder_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let monitor_tag = MonitorTag::from("monitor");
        let _ = heartbeat_monitor_builder_create(100, 200, &mut heartbeat_monitor_builder_handle as *mut FFIHandle);
        let add_heartbeat_monitor_result = health_monitor_builder_add_heartbeat_monitor(
            health_monitor_builder_handle,
            &monitor_tag as *const MonitorTag,
            heartbeat_monitor_builder_handle,
        );
        assert_eq!(add_heartbeat_monitor_result, FFICode::Success);
        let add_logic_monitor_result = health_monitor_builder_add_logic_monitor(
            health_monitor_builder_handle,
            &monitor_tag as *const MonitorTag,
            def_logic_monitor_builder(),
        );
        assert_eq!(add_logic_monitor_result, FFICode::Success);

        let health_monitor_builder_build_result = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );
        assert!(health_monitor_handle.is_null());
        assert_eq!(health_monitor_builder_build_result, FFICode::InvalidArgument);

        // Clean-up not needed - health monitor builder was already consumed by the `build`.
    }

    #[test]
    fn health_monitor_builder_build_null_builder_handle() {
        let mut health_monitor_handle: FFIHandle = null_mut();

        let health_monitor_builder_build_result = health_monitor_builder_build(
            null_mut(),
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );
        assert!(health_monitor_handle.is_null());
        assert_eq!(health_monitor_builder_build_result, FFICode::NullParameter);
    }

    #[test]
    fn health_monitor_builder_build_null_monitor_handle() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);

        let health_monitor_builder_build_result = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            null_mut(),
        );
        assert_eq!(health_monitor_builder_build_result, FFICode::NullParameter);

        // Clean-up.
        health_monitor_builder_destroy(health_monitor_builder_handle);
    }

    #[test]
    fn health_monitor_builder_build_thread_parameters() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut deadline_monitor_builder_handle = null_mut();
        let mut thread_parameters_handle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let _ = deadline_monitor_builder_create(&mut deadline_monitor_builder_handle as *mut FFIHandle);
        add_test_deadline(deadline_monitor_builder_handle);
        let _ = health_monitor_builder_add_deadline_monitor(
            health_monitor_builder_handle,
            &deadline_monitor_tag as *const MonitorTag,
            deadline_monitor_builder_handle,
        );

        let _ = thread_parameters_create(&mut thread_parameters_handle as *mut FFIHandle);

        let health_monitor_builder_build_result = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            thread_parameters_handle,
            &mut health_monitor_handle as *mut FFIHandle,
        );
        assert!(!health_monitor_handle.is_null());
        assert_eq!(health_monitor_builder_build_result, FFICode::Success);

        // Clean-up.
        health_monitor_destroy(health_monitor_handle);
    }

    #[test]
    fn health_monitor_builder_add_deadline_monitor_succeeds() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut deadline_monitor_builder_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);

        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let _ = deadline_monitor_builder_create(&mut deadline_monitor_builder_handle as *mut FFIHandle);

        let health_monitor_builder_add_deadline_monitor_result = health_monitor_builder_add_deadline_monitor(
            health_monitor_builder_handle,
            &deadline_monitor_tag as *const MonitorTag,
            deadline_monitor_builder_handle,
        );
        assert_eq!(health_monitor_builder_add_deadline_monitor_result, FFICode::Success);

        // Clean-up.
        health_monitor_builder_destroy(health_monitor_builder_handle);
    }

    #[test]
    fn health_monitor_builder_add_deadline_monitor_null_hmon_builder() {
        let mut deadline_monitor_builder_handle: FFIHandle = null_mut();

        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let _ = deadline_monitor_builder_create(&mut deadline_monitor_builder_handle as *mut FFIHandle);

        let health_monitor_builder_add_deadline_monitor_result = health_monitor_builder_add_deadline_monitor(
            null_mut(),
            &deadline_monitor_tag as *const MonitorTag,
            deadline_monitor_builder_handle,
        );
        assert_eq!(
            health_monitor_builder_add_deadline_monitor_result,
            FFICode::NullParameter
        );

        // Clean-up.
        deadline_monitor_builder_destroy(deadline_monitor_builder_handle);
    }

    #[test]
    fn health_monitor_builder_add_deadline_monitor_null_monitor_tag() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut deadline_monitor_builder_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let _ = deadline_monitor_builder_create(&mut deadline_monitor_builder_handle as *mut FFIHandle);

        let health_monitor_builder_add_deadline_monitor_result = health_monitor_builder_add_deadline_monitor(
            health_monitor_builder_handle,
            null_mut(),
            deadline_monitor_builder_handle,
        );
        assert_eq!(
            health_monitor_builder_add_deadline_monitor_result,
            FFICode::NullParameter
        );

        // Clean-up.
        deadline_monitor_builder_destroy(deadline_monitor_builder_handle);
        health_monitor_builder_destroy(health_monitor_builder_handle);
    }

    #[test]
    fn health_monitor_builder_add_deadline_monitor_null_deadline_monitor_builder() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");

        let health_monitor_builder_add_deadline_monitor_result = health_monitor_builder_add_deadline_monitor(
            health_monitor_builder_handle,
            &deadline_monitor_tag as *const MonitorTag,
            null_mut(),
        );
        assert_eq!(
            health_monitor_builder_add_deadline_monitor_result,
            FFICode::NullParameter
        );

        // Clean-up.
        health_monitor_builder_destroy(health_monitor_builder_handle);
    }

    #[test]
    fn health_monitor_builder_add_heartbeat_monitor_succeeds() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut heartbeat_monitor_builder_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);

        let heartbeat_monitor_tag = MonitorTag::from("heartbeat_monitor");
        let _ = heartbeat_monitor_builder_create(100, 200, &mut heartbeat_monitor_builder_handle as *mut FFIHandle);

        let health_monitor_builder_add_heartbeat_monitor_result = health_monitor_builder_add_heartbeat_monitor(
            health_monitor_builder_handle,
            &heartbeat_monitor_tag as *const MonitorTag,
            heartbeat_monitor_builder_handle,
        );
        assert_eq!(health_monitor_builder_add_heartbeat_monitor_result, FFICode::Success);

        // Clean-up.
        health_monitor_builder_destroy(health_monitor_builder_handle);
    }

    #[test]
    fn health_monitor_builder_add_heartbeat_monitor_null_hmon_builder() {
        let mut heartbeat_monitor_builder_handle: FFIHandle = null_mut();

        let heartbeat_monitor_tag = MonitorTag::from("heartbeat_monitor");
        let _ = heartbeat_monitor_builder_create(100, 200, &mut heartbeat_monitor_builder_handle as *mut FFIHandle);

        let health_monitor_builder_add_heartbeat_monitor_result = health_monitor_builder_add_heartbeat_monitor(
            null_mut(),
            &heartbeat_monitor_tag as *const MonitorTag,
            heartbeat_monitor_builder_handle,
        );
        assert_eq!(
            health_monitor_builder_add_heartbeat_monitor_result,
            FFICode::NullParameter
        );

        // Clean-up.
        heartbeat_monitor_builder_destroy(heartbeat_monitor_builder_handle);
    }

    #[test]
    fn health_monitor_builder_add_heartbeat_monitor_null_monitor_tag() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut heartbeat_monitor_builder_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let _ = heartbeat_monitor_builder_create(100, 200, &mut heartbeat_monitor_builder_handle as *mut FFIHandle);

        let health_monitor_builder_add_heartbeat_monitor_result = health_monitor_builder_add_heartbeat_monitor(
            health_monitor_builder_handle,
            null_mut(),
            heartbeat_monitor_builder_handle,
        );
        assert_eq!(
            health_monitor_builder_add_heartbeat_monitor_result,
            FFICode::NullParameter
        );

        // Clean-up.
        heartbeat_monitor_builder_destroy(heartbeat_monitor_builder_handle);
        health_monitor_builder_destroy(health_monitor_builder_handle);
    }

    #[test]
    fn health_monitor_builder_add_heartbeat_monitor_null_heartbeat_monitor_builder() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let heartbeat_monitor_tag = MonitorTag::from("heartbeat_monitor");

        let health_monitor_builder_add_heartbeat_monitor_result = health_monitor_builder_add_heartbeat_monitor(
            health_monitor_builder_handle,
            &heartbeat_monitor_tag as *const MonitorTag,
            null_mut(),
        );
        assert_eq!(
            health_monitor_builder_add_heartbeat_monitor_result,
            FFICode::NullParameter
        );

        // Clean-up.
        health_monitor_builder_destroy(health_monitor_builder_handle);
    }

    #[test]
    fn health_monitor_builder_add_logic_monitor_succeeds() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut logic_monitor_builder_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);

        let logic_monitor_tag = MonitorTag::from("logic_monitor");
        let initial_state = StateTag::from("initial_state");
        let _ = logic_monitor_builder_create(
            &initial_state as *const StateTag,
            &mut logic_monitor_builder_handle as *mut FFIHandle,
        );

        let health_monitor_builder_add_logic_monitor_result = health_monitor_builder_add_logic_monitor(
            health_monitor_builder_handle,
            &logic_monitor_tag as *const MonitorTag,
            logic_monitor_builder_handle,
        );
        assert_eq!(health_monitor_builder_add_logic_monitor_result, FFICode::Success);

        // Clean-up.
        health_monitor_builder_destroy(health_monitor_builder_handle);
    }

    #[test]
    fn health_monitor_builder_add_logic_monitor_null_hmon_builder() {
        let mut logic_monitor_builder_handle: FFIHandle = null_mut();

        let logic_monitor_tag = MonitorTag::from("logic_monitor");
        let initial_state = StateTag::from("initial_state");
        let _ = logic_monitor_builder_create(
            &initial_state as *const StateTag,
            &mut logic_monitor_builder_handle as *mut FFIHandle,
        );

        let health_monitor_builder_add_logic_monitor_result = health_monitor_builder_add_logic_monitor(
            null_mut(),
            &logic_monitor_tag as *const MonitorTag,
            logic_monitor_builder_handle,
        );
        assert_eq!(health_monitor_builder_add_logic_monitor_result, FFICode::NullParameter);

        // Clean-up.
        logic_monitor_builder_destroy(logic_monitor_builder_handle);
    }

    #[test]
    fn health_monitor_builder_add_logic_monitor_null_monitor_tag() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut logic_monitor_builder_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let initial_state = StateTag::from("initial_state");
        let _ = logic_monitor_builder_create(
            &initial_state as *const StateTag,
            &mut logic_monitor_builder_handle as *mut FFIHandle,
        );

        let health_monitor_builder_add_logic_monitor_result = health_monitor_builder_add_logic_monitor(
            health_monitor_builder_handle,
            null_mut(),
            logic_monitor_builder_handle,
        );
        assert_eq!(health_monitor_builder_add_logic_monitor_result, FFICode::NullParameter);

        // Clean-up.
        logic_monitor_builder_destroy(logic_monitor_builder_handle);
        health_monitor_builder_destroy(health_monitor_builder_handle);
    }

    #[test]
    fn health_monitor_builder_add_logic_monitor_null_logic_monitor_builder() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let logic_monitor_tag = MonitorTag::from("logic_monitor");

        let health_monitor_builder_add_logic_monitor_result = health_monitor_builder_add_logic_monitor(
            health_monitor_builder_handle,
            &logic_monitor_tag as *const MonitorTag,
            null_mut(),
        );
        assert_eq!(health_monitor_builder_add_logic_monitor_result, FFICode::NullParameter);

        // Clean-up.
        health_monitor_builder_destroy(health_monitor_builder_handle);
    }

    #[test]
    fn health_monitor_get_deadline_monitor_succeeds() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut deadline_monitor_builder_handle: FFIHandle = null_mut();
        let mut deadline_monitor_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let _ = deadline_monitor_builder_create(&mut deadline_monitor_builder_handle as *mut FFIHandle);
        add_test_deadline(deadline_monitor_builder_handle);
        let _ = health_monitor_builder_add_deadline_monitor(
            health_monitor_builder_handle,
            &deadline_monitor_tag as *const MonitorTag,
            deadline_monitor_builder_handle,
        );
        let _ = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );

        let health_monitor_get_deadline_monitor_result = health_monitor_get_deadline_monitor(
            health_monitor_handle,
            &deadline_monitor_tag as *const MonitorTag,
            &mut deadline_monitor_handle as *mut FFIHandle,
        );
        assert!(!deadline_monitor_handle.is_null());
        assert_eq!(health_monitor_get_deadline_monitor_result, FFICode::Success);

        // Clean-up.
        deadline_monitor_destroy(deadline_monitor_handle);
        health_monitor_destroy(health_monitor_handle);
    }

    #[test]
    fn health_monitor_get_deadline_monitor_already_taken() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut deadline_monitor_builder_handle: FFIHandle = null_mut();
        let mut deadline_monitor_1_handle: FFIHandle = null_mut();
        let mut deadline_monitor_2_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let _ = deadline_monitor_builder_create(&mut deadline_monitor_builder_handle as *mut FFIHandle);
        add_test_deadline(deadline_monitor_builder_handle);
        let _ = health_monitor_builder_add_deadline_monitor(
            health_monitor_builder_handle,
            &deadline_monitor_tag as *const MonitorTag,
            deadline_monitor_builder_handle,
        );
        let _ = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );

        // First get.
        let health_monitor_get_deadline_monitor_result_1 = health_monitor_get_deadline_monitor(
            health_monitor_handle,
            &deadline_monitor_tag as *const MonitorTag,
            &mut deadline_monitor_1_handle as *mut FFIHandle,
        );
        assert!(!deadline_monitor_1_handle.is_null());
        assert_eq!(health_monitor_get_deadline_monitor_result_1, FFICode::Success);

        // Second get.
        let health_monitor_get_deadline_monitor_result_2 = health_monitor_get_deadline_monitor(
            health_monitor_handle,
            &deadline_monitor_tag as *const MonitorTag,
            &mut deadline_monitor_2_handle as *mut FFIHandle,
        );
        assert!(deadline_monitor_2_handle.is_null());
        assert_eq!(health_monitor_get_deadline_monitor_result_2, FFICode::AlreadyTaken);

        // Clean-up.
        deadline_monitor_destroy(deadline_monitor_1_handle);
        health_monitor_destroy(health_monitor_handle);
    }

    #[test]
    fn health_monitor_get_deadline_monitor_null_hmon() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut deadline_monitor_builder_handle: FFIHandle = null_mut();
        let mut deadline_monitor_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let _ = deadline_monitor_builder_create(&mut deadline_monitor_builder_handle as *mut FFIHandle);
        add_test_deadline(deadline_monitor_builder_handle);
        let _ = health_monitor_builder_add_deadline_monitor(
            health_monitor_builder_handle,
            &deadline_monitor_tag as *const MonitorTag,
            deadline_monitor_builder_handle,
        );
        let _ = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );

        let health_monitor_get_deadline_monitor_result = health_monitor_get_deadline_monitor(
            null_mut(),
            &deadline_monitor_tag as *const MonitorTag,
            &mut deadline_monitor_handle as *mut FFIHandle,
        );
        assert!(deadline_monitor_handle.is_null());
        assert_eq!(health_monitor_get_deadline_monitor_result, FFICode::NullParameter);

        // Clean-up.
        health_monitor_destroy(health_monitor_handle);
    }

    #[test]
    fn health_monitor_get_deadline_monitor_null_monitor_tag() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut deadline_monitor_builder_handle: FFIHandle = null_mut();
        let mut deadline_monitor_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let _ = deadline_monitor_builder_create(&mut deadline_monitor_builder_handle as *mut FFIHandle);
        add_test_deadline(deadline_monitor_builder_handle);
        let _ = health_monitor_builder_add_deadline_monitor(
            health_monitor_builder_handle,
            &deadline_monitor_tag as *const MonitorTag,
            deadline_monitor_builder_handle,
        );
        let _ = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );

        let health_monitor_get_deadline_monitor_result = health_monitor_get_deadline_monitor(
            health_monitor_handle,
            null_mut(),
            &mut deadline_monitor_handle as *mut FFIHandle,
        );
        assert!(deadline_monitor_handle.is_null());
        assert_eq!(health_monitor_get_deadline_monitor_result, FFICode::NullParameter);

        // Clean-up.
        health_monitor_destroy(health_monitor_handle);
    }

    #[test]
    fn health_monitor_get_deadline_monitor_null_deadline_monitor() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut deadline_monitor_builder_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let _ = deadline_monitor_builder_create(&mut deadline_monitor_builder_handle as *mut FFIHandle);
        add_test_deadline(deadline_monitor_builder_handle);
        let _ = health_monitor_builder_add_deadline_monitor(
            health_monitor_builder_handle,
            &deadline_monitor_tag as *const MonitorTag,
            deadline_monitor_builder_handle,
        );
        let _ = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );

        let health_monitor_get_deadline_monitor_result = health_monitor_get_deadline_monitor(
            health_monitor_handle,
            &deadline_monitor_tag as *const MonitorTag,
            null_mut(),
        );
        assert_eq!(health_monitor_get_deadline_monitor_result, FFICode::NullParameter);

        // Clean-up.
        health_monitor_destroy(health_monitor_handle);
    }

    #[test]
    fn health_monitor_get_heartbeat_monitor_succeeds() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut heartbeat_monitor_builder_handle: FFIHandle = null_mut();
        let mut heartbeat_monitor_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let heartbeat_monitor_tag = MonitorTag::from("heartbeat_monitor");
        let _ = heartbeat_monitor_builder_create(100, 200, &mut heartbeat_monitor_builder_handle as *mut FFIHandle);
        let _ = health_monitor_builder_add_heartbeat_monitor(
            health_monitor_builder_handle,
            &heartbeat_monitor_tag as *const MonitorTag,
            heartbeat_monitor_builder_handle,
        );
        let _ = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );

        let health_monitor_get_heartbeat_monitor_result = health_monitor_get_heartbeat_monitor(
            health_monitor_handle,
            &heartbeat_monitor_tag as *const MonitorTag,
            &mut heartbeat_monitor_handle as *mut FFIHandle,
        );
        assert!(!heartbeat_monitor_handle.is_null());
        assert_eq!(health_monitor_get_heartbeat_monitor_result, FFICode::Success);

        // Clean-up.
        heartbeat_monitor_destroy(heartbeat_monitor_handle);
        health_monitor_destroy(health_monitor_handle);
    }

    #[test]
    fn health_monitor_get_heartbeat_monitor_already_taken() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut heartbeat_monitor_builder_handle: FFIHandle = null_mut();
        let mut heartbeat_monitor_1_handle: FFIHandle = null_mut();
        let mut heartbeat_monitor_2_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let heartbeat_monitor_tag = MonitorTag::from("heartbeat_monitor");
        let _ = heartbeat_monitor_builder_create(100, 200, &mut heartbeat_monitor_builder_handle as *mut FFIHandle);
        let _ = health_monitor_builder_add_heartbeat_monitor(
            health_monitor_builder_handle,
            &heartbeat_monitor_tag as *const MonitorTag,
            heartbeat_monitor_builder_handle,
        );
        let _ = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );

        // First get.
        let health_monitor_get_heartbeat_monitor_result_1 = health_monitor_get_heartbeat_monitor(
            health_monitor_handle,
            &heartbeat_monitor_tag as *const MonitorTag,
            &mut heartbeat_monitor_1_handle as *mut FFIHandle,
        );
        assert!(!heartbeat_monitor_1_handle.is_null());
        assert_eq!(health_monitor_get_heartbeat_monitor_result_1, FFICode::Success);

        // Second get.
        let health_monitor_get_heartbeat_monitor_result_2 = health_monitor_get_heartbeat_monitor(
            health_monitor_handle,
            &heartbeat_monitor_tag as *const MonitorTag,
            &mut heartbeat_monitor_2_handle as *mut FFIHandle,
        );
        assert!(heartbeat_monitor_2_handle.is_null());
        assert_eq!(health_monitor_get_heartbeat_monitor_result_2, FFICode::AlreadyTaken);

        // Clean-up.
        heartbeat_monitor_destroy(heartbeat_monitor_1_handle);
        health_monitor_destroy(health_monitor_handle);
    }

    #[test]
    fn health_monitor_get_heartbeat_monitor_null_hmon() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut heartbeat_monitor_builder_handle: FFIHandle = null_mut();
        let mut heartbeat_monitor_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let heartbeat_monitor_tag = MonitorTag::from("heartbeat_monitor");
        let _ = heartbeat_monitor_builder_create(100, 200, &mut heartbeat_monitor_builder_handle as *mut FFIHandle);
        let _ = health_monitor_builder_add_heartbeat_monitor(
            health_monitor_builder_handle,
            &heartbeat_monitor_tag as *const MonitorTag,
            heartbeat_monitor_builder_handle,
        );
        let _ = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );

        let health_monitor_get_heartbeat_monitor_result = health_monitor_get_heartbeat_monitor(
            null_mut(),
            &heartbeat_monitor_tag as *const MonitorTag,
            &mut heartbeat_monitor_handle as *mut FFIHandle,
        );
        assert!(heartbeat_monitor_handle.is_null());
        assert_eq!(health_monitor_get_heartbeat_monitor_result, FFICode::NullParameter);

        // Clean-up.
        health_monitor_destroy(health_monitor_handle);
    }

    #[test]
    fn health_monitor_get_heartbeat_monitor_null_monitor_tag() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut heartbeat_monitor_builder_handle: FFIHandle = null_mut();
        let mut heartbeat_monitor_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let heartbeat_monitor_tag = MonitorTag::from("heartbeat_monitor");
        let _ = heartbeat_monitor_builder_create(100, 200, &mut heartbeat_monitor_builder_handle as *mut FFIHandle);
        let _ = health_monitor_builder_add_heartbeat_monitor(
            health_monitor_builder_handle,
            &heartbeat_monitor_tag as *const MonitorTag,
            heartbeat_monitor_builder_handle,
        );
        let _ = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );

        let health_monitor_get_heartbeat_monitor_result = health_monitor_get_heartbeat_monitor(
            health_monitor_handle,
            null_mut(),
            &mut heartbeat_monitor_handle as *mut FFIHandle,
        );
        assert!(heartbeat_monitor_handle.is_null());
        assert_eq!(health_monitor_get_heartbeat_monitor_result, FFICode::NullParameter);

        // Clean-up.
        health_monitor_destroy(health_monitor_handle);
    }

    #[test]
    fn health_monitor_get_heartbeat_monitor_null_heartbeat_monitor() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut heartbeat_monitor_builder_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let heartbeat_monitor_tag = MonitorTag::from("heartbeat_monitor");
        let _ = heartbeat_monitor_builder_create(100, 200, &mut heartbeat_monitor_builder_handle as *mut FFIHandle);
        let _ = health_monitor_builder_add_heartbeat_monitor(
            health_monitor_builder_handle,
            &heartbeat_monitor_tag as *const MonitorTag,
            heartbeat_monitor_builder_handle,
        );
        let _ = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );

        let health_monitor_get_heartbeat_monitor_result = health_monitor_get_heartbeat_monitor(
            health_monitor_handle,
            &heartbeat_monitor_tag as *const MonitorTag,
            null_mut(),
        );
        assert_eq!(health_monitor_get_heartbeat_monitor_result, FFICode::NullParameter);

        // Clean-up.
        health_monitor_destroy(health_monitor_handle);
    }

    #[test]
    fn health_monitor_get_logic_monitor_succeeds() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut logic_monitor_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let logic_monitor_tag = MonitorTag::from("logic_monitor");
        let logic_monitor_builder_handle = def_logic_monitor_builder();
        let _ = health_monitor_builder_add_logic_monitor(
            health_monitor_builder_handle,
            &logic_monitor_tag as *const MonitorTag,
            logic_monitor_builder_handle,
        );
        let _ = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );

        let health_monitor_get_logic_monitor_result = health_monitor_get_logic_monitor(
            health_monitor_handle,
            &logic_monitor_tag as *const MonitorTag,
            &mut logic_monitor_handle as *mut FFIHandle,
        );
        assert!(!logic_monitor_handle.is_null());
        assert_eq!(health_monitor_get_logic_monitor_result, FFICode::Success);

        // Clean-up.
        logic_monitor_destroy(logic_monitor_handle);
        health_monitor_destroy(health_monitor_handle);
    }

    #[test]
    fn health_monitor_get_logic_monitor_already_taken() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut logic_monitor_1_handle: FFIHandle = null_mut();
        let mut logic_monitor_2_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let logic_monitor_tag = MonitorTag::from("logic_monitor");
        let logic_monitor_builder_handle = def_logic_monitor_builder();
        let _ = health_monitor_builder_add_logic_monitor(
            health_monitor_builder_handle,
            &logic_monitor_tag as *const MonitorTag,
            logic_monitor_builder_handle,
        );
        let _ = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );

        // First get.
        let health_monitor_get_logic_monitor_result_1 = health_monitor_get_logic_monitor(
            health_monitor_handle,
            &logic_monitor_tag as *const MonitorTag,
            &mut logic_monitor_1_handle as *mut FFIHandle,
        );
        assert!(!logic_monitor_1_handle.is_null());
        assert_eq!(health_monitor_get_logic_monitor_result_1, FFICode::Success);

        // Second get.
        let health_monitor_get_logic_monitor_result_2 = health_monitor_get_logic_monitor(
            health_monitor_handle,
            &logic_monitor_tag as *const MonitorTag,
            &mut logic_monitor_2_handle as *mut FFIHandle,
        );
        assert!(logic_monitor_2_handle.is_null());
        assert_eq!(health_monitor_get_logic_monitor_result_2, FFICode::AlreadyTaken);

        // Clean-up.
        logic_monitor_destroy(logic_monitor_1_handle);
        health_monitor_destroy(health_monitor_handle);
    }

    #[test]
    fn health_monitor_get_logic_monitor_null_hmon() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut logic_monitor_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let logic_monitor_tag = MonitorTag::from("logic_monitor");
        let logic_monitor_builder_handle = def_logic_monitor_builder();
        let _ = health_monitor_builder_add_logic_monitor(
            health_monitor_builder_handle,
            &logic_monitor_tag as *const MonitorTag,
            logic_monitor_builder_handle,
        );
        let _ = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );

        let health_monitor_get_logic_monitor_result = health_monitor_get_logic_monitor(
            null_mut(),
            &logic_monitor_tag as *const MonitorTag,
            &mut logic_monitor_handle as *mut FFIHandle,
        );
        assert!(logic_monitor_handle.is_null());
        assert_eq!(health_monitor_get_logic_monitor_result, FFICode::NullParameter);

        // Clean-up.
        health_monitor_destroy(health_monitor_handle);
    }

    #[test]
    fn health_monitor_get_logic_monitor_null_monitor_tag() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut logic_monitor_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let logic_monitor_tag = MonitorTag::from("logic_monitor");
        let logic_monitor_builder_handle = def_logic_monitor_builder();
        let _ = health_monitor_builder_add_logic_monitor(
            health_monitor_builder_handle,
            &logic_monitor_tag as *const MonitorTag,
            logic_monitor_builder_handle,
        );
        let _ = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );

        let health_monitor_get_logic_monitor_result = health_monitor_get_logic_monitor(
            health_monitor_handle,
            null_mut(),
            &mut logic_monitor_handle as *mut FFIHandle,
        );
        assert!(logic_monitor_handle.is_null());
        assert_eq!(health_monitor_get_logic_monitor_result, FFICode::NullParameter);

        // Clean-up.
        health_monitor_destroy(health_monitor_handle);
    }

    #[test]
    fn health_monitor_get_logic_monitor_null_logic_monitor() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let logic_monitor_tag = MonitorTag::from("logic_monitor");
        let logic_monitor_builder_handle = def_logic_monitor_builder();
        let _ = health_monitor_builder_add_logic_monitor(
            health_monitor_builder_handle,
            &logic_monitor_tag as *const MonitorTag,
            logic_monitor_builder_handle,
        );
        let _ = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );

        let health_monitor_get_logic_monitor_result = health_monitor_get_logic_monitor(
            health_monitor_handle,
            &logic_monitor_tag as *const MonitorTag,
            null_mut(),
        );
        assert_eq!(health_monitor_get_logic_monitor_result, FFICode::NullParameter);

        // Clean-up.
        health_monitor_destroy(health_monitor_handle);
    }

    #[test]
    #[cfg_attr(miri, ignore)]
    fn health_monitor_start_succeeds() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut deadline_monitor_builder_handle: FFIHandle = null_mut();
        let mut deadline_monitor_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let _ = deadline_monitor_builder_create(&mut deadline_monitor_builder_handle as *mut FFIHandle);
        add_test_deadline(deadline_monitor_builder_handle);
        let _ = health_monitor_builder_add_deadline_monitor(
            health_monitor_builder_handle,
            &deadline_monitor_tag as *const MonitorTag,
            deadline_monitor_builder_handle,
        );
        let _ = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );

        let _ = health_monitor_get_deadline_monitor(
            health_monitor_handle,
            &deadline_monitor_tag as *const MonitorTag,
            &mut deadline_monitor_handle as *mut FFIHandle,
        );

        let health_monitor_start_result = health_monitor_start(health_monitor_handle);
        assert_eq!(health_monitor_start_result, FFICode::Success);

        // Clean-up.
        deadline_monitor_destroy(deadline_monitor_handle);
        health_monitor_destroy(health_monitor_handle);
    }

    #[test]
    fn health_monitor_start_monitor_not_taken() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut deadline_monitor_builder_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let _ = deadline_monitor_builder_create(&mut deadline_monitor_builder_handle as *mut FFIHandle);
        add_test_deadline(deadline_monitor_builder_handle);
        let _ = health_monitor_builder_add_deadline_monitor(
            health_monitor_builder_handle,
            &deadline_monitor_tag as *const MonitorTag,
            deadline_monitor_builder_handle,
        );
        let _ = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );

        let health_monitor_start_result = health_monitor_start(health_monitor_handle);
        assert_eq!(health_monitor_start_result, FFICode::NotTaken);

        // Clean-up.
        health_monitor_destroy(health_monitor_handle);
    }

    #[test]
    fn health_monitor_start_null_hmon() {
        let health_monitor_start_result = health_monitor_start(null_mut());
        assert_eq!(health_monitor_start_result, FFICode::NullParameter);
    }

    /// Builds a health monitor with one deadline monitor over the FFI and returns its handle.
    fn build_with_deadline_monitor(deadline_monitor_tag: &MonitorTag) -> FFIHandle {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut deadline_monitor_builder_handle: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let _ = deadline_monitor_builder_create(&mut deadline_monitor_builder_handle as *mut FFIHandle);
        add_test_deadline(deadline_monitor_builder_handle);
        let _ = health_monitor_builder_add_deadline_monitor(
            health_monitor_builder_handle,
            deadline_monitor_tag as *const MonitorTag,
            deadline_monitor_builder_handle,
        );
        let build_result = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );
        assert_eq!(build_result, FFICode::Success);
        health_monitor_handle
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_once")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that a second start over the FFI returns AlreadyStarted.")]
    #[test]
    #[cfg_attr(miri, ignore)]
    fn health_monitor_start_twice() {
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let health_monitor_handle = build_with_deadline_monitor(&deadline_monitor_tag);
        let mut deadline_monitor_handle: FFIHandle = null_mut();
        let _ = health_monitor_get_deadline_monitor(
            health_monitor_handle,
            &deadline_monitor_tag as *const MonitorTag,
            &mut deadline_monitor_handle as *mut FFIHandle,
        );

        assert_eq!(health_monitor_start(health_monitor_handle), FFICode::Success);
        assert_eq!(health_monitor_start(health_monitor_handle), FFICode::AlreadyStarted);

        // Clean-up.
        deadline_monitor_destroy(deadline_monitor_handle);
        health_monitor_destroy(health_monitor_handle);
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_once")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that a start over the FFI that failed with NotTaken succeeds once the monitor is taken.")]
    #[test]
    #[cfg_attr(miri, ignore)]
    fn health_monitor_start_retried_after_not_taken() {
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let health_monitor_handle = build_with_deadline_monitor(&deadline_monitor_tag);
        assert_eq!(health_monitor_start(health_monitor_handle), FFICode::NotTaken);

        let mut deadline_monitor_handle: FFIHandle = null_mut();
        let get_result = health_monitor_get_deadline_monitor(
            health_monitor_handle,
            &deadline_monitor_tag as *const MonitorTag,
            &mut deadline_monitor_handle as *mut FFIHandle,
        );
        assert_eq!(get_result, FFICode::Success);
        assert_eq!(health_monitor_start(health_monitor_handle), FFICode::Success);

        // Clean-up.
        deadline_monitor_destroy(deadline_monitor_handle);
        health_monitor_destroy(health_monitor_handle);
    }

    #[test]
    fn health_monitor_destroy_null_hmon() {
        let health_monitor_destroy_result = health_monitor_destroy(null_mut());
        assert_eq!(health_monitor_destroy_result, FFICode::NullParameter);
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__cfg_no_monitor, comp_req__health_monitor__monitor_once, comp_req__health_monitor__dl_failed_reuse, comp_req__health_monitor__lg_invalid_trans, comp_req__health_monitor__lg_unknown_state, comp_req__health_monitor__fail_silent")]
    // #[record_property("TestType", "interface-test")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that the FFI code of every error has the value of the error.")]
    #[test]
    fn ffi_codes_match_error_values() {
        use HealthMonitorError::*;
        let errors = [
            UnknownTag,
            AlreadyTaken,
            NotTaken,
            AlreadyStarted,
            NoMonitors,
            InvalidArgument,
            DeadlineFailed,
            InvalidTransition,
            InvalidState,
            SupervisorUnavailable,
        ];
        for error in errors {
            assert_eq!(FFICode::from(error) as u8 as u32, error as u32);
        }
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_once")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that every getter returns AlreadyStarted after start, whatever the tag.")]
    #[test]
    #[cfg_attr(miri, ignore)]
    fn health_monitor_get_after_start_returns_already_started() {
        let mut health_monitor_builder_handle: FFIHandle = null_mut();
        let mut health_monitor_handle: FFIHandle = null_mut();
        let mut deadline_monitor_builder_handle: FFIHandle = null_mut();
        let mut deadline_monitor_handle: FFIHandle = null_mut();
        let mut monitor_handle_out: FFIHandle = null_mut();

        let _ = health_monitor_builder_create(&mut health_monitor_builder_handle as *mut FFIHandle);
        let deadline_monitor_tag = MonitorTag::from("deadline_monitor");
        let _ = deadline_monitor_builder_create(&mut deadline_monitor_builder_handle as *mut FFIHandle);
        add_test_deadline(deadline_monitor_builder_handle);
        let _ = health_monitor_builder_add_deadline_monitor(
            health_monitor_builder_handle,
            &deadline_monitor_tag as *const MonitorTag,
            deadline_monitor_builder_handle,
        );
        let _ = health_monitor_builder_build(
            health_monitor_builder_handle,
            null_mut(),
            null_mut(),
            null_mut(),
            &mut health_monitor_handle as *mut FFIHandle,
        );
        let _ = health_monitor_get_deadline_monitor(
            health_monitor_handle,
            &deadline_monitor_tag as *const MonitorTag,
            &mut deadline_monitor_handle as *mut FFIHandle,
        );
        assert_eq!(health_monitor_start(health_monitor_handle), FFICode::Success);

        let unknown_tag = MonitorTag::from("unknown");
        let deadline_result = health_monitor_get_deadline_monitor(
            health_monitor_handle,
            &deadline_monitor_tag as *const MonitorTag,
            &mut monitor_handle_out as *mut FFIHandle,
        );
        assert_eq!(deadline_result, FFICode::AlreadyStarted);
        let heartbeat_result = health_monitor_get_heartbeat_monitor(
            health_monitor_handle,
            &unknown_tag as *const MonitorTag,
            &mut monitor_handle_out as *mut FFIHandle,
        );
        assert_eq!(heartbeat_result, FFICode::AlreadyStarted);
        let logic_result = health_monitor_get_logic_monitor(
            health_monitor_handle,
            &unknown_tag as *const MonitorTag,
            &mut monitor_handle_out as *mut FFIHandle,
        );
        assert_eq!(logic_result, FFICode::AlreadyStarted);
        assert!(monitor_handle_out.is_null());

        // Clean-up.
        deadline_monitor_destroy(deadline_monitor_handle);
        health_monitor_destroy(health_monitor_handle);
    }
}
