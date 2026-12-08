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
use crate::errors;
use libc::{c_char, c_void};
use std::ffi::CString;

#[link(name = "alive")]
unsafe extern "C" {
    fn score_lcm_alive_initialize(instanceSpecifier: *const c_char) -> *mut c_void;
    fn score_lcm_alive_deinitialize(instance: *mut c_void);
    fn score_lcm_alive_report_alive(instance: *mut c_void);
    unsafe fn score_lcm_alive_report_failure(instance: *mut c_void);
}

pub struct Alive {
    instance_ptr: *mut c_void,
}

// SAFETY: the C++ Alive instance does not bind its handle to the creating thread.
unsafe impl Send for Alive {}

impl Alive {
    pub fn new(instance: &str) -> Result<Self, Box<dyn std::error::Error>> {
        let name = CString::new(instance)?;

        // SAFETY: `name` is a valid NUL-terminated string that outlives the call.
        // The C++ side copies it.
        let ptr = unsafe { score_lcm_alive_initialize(name.as_ptr()) };

        // `Alive::drop` calls `score_lcm_alive_deinitialize`, which aborts on a null pointer.
        if ptr.is_null() {
            return Err(Box::new(errors::ConstructorError {}));
        }

        Ok(Self { instance_ptr: ptr })
    }

    pub fn report_alive(&self) {
        unsafe {
            score_lcm_alive_report_alive(self.instance_ptr);
        }
    }

    pub fn report_failure(&self) {
        unsafe {
            score_lcm_alive_report_failure(self.instance_ptr);
        }
    }
}

impl Drop for Alive {
    fn drop(&mut self) {
        unsafe {
            score_lcm_alive_deinitialize(self.instance_ptr);
        }
    }
}
