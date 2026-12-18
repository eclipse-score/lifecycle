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

//! Helper for tests of code that aborts the process.

use std::os::unix::process::ExitStatusExt;
use std::process::Command;

/// Environment variable that marks the child process.
const CHILD: &str = "HMON_DEATH_TEST_CHILD";

/// Signal of `std::process::abort`.
const SIGABRT: i32 = 6;

/// Checks that `body` aborts the process.
/// A child process runs the test `test_name` again and runs `body`.
/// `test_name` is the full path of the calling test, for example `common::tests::name`.
/// With a wrong path the child runs no test.
/// The calling test then fails.
pub(crate) fn assert_aborts(test_name: &str, body: impl FnOnce()) {
    if std::env::var_os(CHILD).is_some() {
        body();
        // A child that does not abort ends here with exit code 0.
        std::process::exit(0);
    }

    let status = Command::new(std::env::current_exe().unwrap())
        .args(["--exact", test_name])
        .env(CHILD, "1")
        .status()
        .unwrap();
    assert_eq!(status.signal(), Some(SIGABRT), "child ended with {status}");
}
