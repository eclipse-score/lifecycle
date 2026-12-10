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

//! Mock time for tests.
//!
//! This is a subset of the thread-local clock of the `mock_instant` crate.
//! Each thread has its own clock, which starts at zero and moves only when the thread advances it.

use core::cell::Cell;
use core::time::Duration;

std::thread_local! {
    static TIME: Cell<Duration> = const { Cell::new(Duration::ZERO) };
}

/// Clock of the current thread.
pub(crate) struct MockClock;

impl MockClock {
    /// Move the clock of the current thread forward by `duration`.
    pub(crate) fn advance(duration: Duration) {
        TIME.with(|time| time.set(time.get() + duration));
    }
}

/// Mock of [`std::time::Instant`], read from the clock of the current thread.
#[derive(Clone, Copy)]
pub(crate) struct Instant(Duration);

impl Instant {
    /// Current time of the clock of the current thread.
    pub(crate) fn now() -> Self {
        Self(TIME.with(Cell::get))
    }

    /// Time passed since `self`, zero if `self` is later than now.
    pub(crate) fn elapsed(&self) -> Duration {
        Self::now().0.saturating_sub(self.0)
    }

    /// Time passed from `earlier` to `self`, [`None`] if `earlier` is later than `self`.
    pub(crate) fn checked_duration_since(&self, earlier: Instant) -> Option<Duration> {
        self.0.checked_sub(earlier.0)
    }
}

/// Mock of [`std::thread::sleep`].
/// It sleeps for real, then advances the clock of the current thread by `duration`.
/// The real sleep keeps threads that run in a loop at their real pace.
pub(crate) fn sleep(duration: Duration) {
    std::thread::sleep(duration);
    MockClock::advance(duration);
}

#[cfg(all(test, not(loom)))]
mod tests {
    use crate::mock_time::{sleep, Instant, MockClock};
    use core::time::Duration;
    use std::thread::spawn;

    #[test]
    fn now_moves_only_on_advance() {
        let start = Instant::now();
        assert_eq!(start.elapsed(), Duration::ZERO);

        MockClock::advance(Duration::from_millis(10));
        assert_eq!(start.elapsed(), Duration::from_millis(10));
    }

    #[test]
    fn elapsed_of_later_instant_is_zero() {
        MockClock::advance(Duration::from_millis(10));
        let later = Instant::now();
        // Clock of the other thread is still at zero.
        let elapsed = spawn(move || later.elapsed()).join().unwrap();
        assert_eq!(elapsed, Duration::ZERO);
    }

    #[test]
    fn checked_duration_since_order() {
        let earlier = Instant::now();
        MockClock::advance(Duration::from_millis(10));
        let later = Instant::now();

        assert_eq!(later.checked_duration_since(earlier), Some(Duration::from_millis(10)));
        assert_eq!(earlier.checked_duration_since(later), None);
    }

    #[test]
    fn sleep_advances_clock() {
        let start = Instant::now();
        sleep(Duration::from_millis(1));
        assert_eq!(start.elapsed(), Duration::from_millis(1));
    }

    #[test]
    fn clock_is_per_thread() {
        MockClock::advance(Duration::from_millis(10));
        let other_thread_now = spawn(Instant::now).join().unwrap();
        assert_eq!(
            Instant::now().checked_duration_since(other_thread_now),
            Some(Duration::from_millis(10))
        );
    }
}
