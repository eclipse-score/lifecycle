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
use core::ops::{Add, AddAssign, Sub};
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
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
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

    /// Time passed from `earlier` to `self`, zero if `earlier` is later than `self`.
    pub(crate) fn saturating_duration_since(&self, earlier: Instant) -> Duration {
        self.0.saturating_sub(earlier.0)
    }

    /// `self + duration`, [`None`] past the clock range.
    pub(crate) fn checked_add(&self, duration: Duration) -> Option<Instant> {
        self.0.checked_add(duration).map(Self)
    }
}

impl Add<Duration> for Instant {
    type Output = Instant;

    fn add(self, duration: Duration) -> Instant {
        Self(self.0 + duration)
    }
}

impl AddAssign<Duration> for Instant {
    fn add_assign(&mut self, duration: Duration) {
        self.0 += duration;
    }
}

impl Sub<Duration> for Instant {
    type Output = Instant;

    fn sub(self, duration: Duration) -> Instant {
        Self(self.0 - duration)
    }
}

impl Sub<Instant> for Instant {
    type Output = Duration;

    /// Zero if `earlier` is later than `self`, like [`std::time::Instant`].
    fn sub(self, earlier: Instant) -> Duration {
        self.saturating_duration_since(earlier)
    }
}

/// Mock of [`std::thread::sleep`].
/// It sleeps for real, then advances the clock of the current thread by `duration`.
/// The real sleep keeps threads that run in a loop at their real pace.
#[cfg(not(loom))]
pub(crate) fn sleep(duration: Duration) {
    std::thread::sleep(duration);
    MockClock::advance(duration);
}

/// Mock of a timed wait, such as [`std::sync::Condvar::wait_timeout`].
/// `wait` waits for real for at most `timeout`.
/// Then the clock of the current thread advances by the real wait time, at most `timeout`.
pub(crate) fn timed_wait<R>(timeout: Duration, wait: impl FnOnce(Duration) -> R) -> R {
    let start = std::time::Instant::now();
    let result = wait(timeout);
    MockClock::advance(start.elapsed().min(timeout));
    result
}

#[cfg(all(test, not(loom)))]
mod tests {
    use crate::mock_time::{sleep, timed_wait, Instant, MockClock};
    use core::time::Duration;
    use std::sync::{Condvar, Mutex};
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

    #[test]
    fn saturating_duration_since_order() {
        let earlier = Instant::now();
        MockClock::advance(Duration::from_millis(10));
        let later = Instant::now();

        assert_eq!(later.saturating_duration_since(earlier), Duration::from_millis(10));
        assert_eq!(earlier.saturating_duration_since(later), Duration::ZERO);
        assert_eq!(later - earlier, Duration::from_millis(10));
        assert_eq!(earlier - later, Duration::ZERO);
    }

    #[test]
    fn add_and_sub_duration() {
        let start = Instant::now();
        let mut later = start + Duration::from_millis(10);
        assert_eq!(later - Duration::from_millis(10), start);

        later += Duration::from_millis(5);
        assert_eq!(later, start + Duration::from_millis(15));
        assert!(start < later);
    }

    #[test]
    fn checked_add_past_clock_range_is_none() {
        MockClock::advance(Duration::from_nanos(1));
        let now = Instant::now();

        assert_eq!(now.checked_add(Duration::ZERO), Some(now));
        assert_eq!(now.checked_add(Duration::MAX), None);
    }

    #[test]
    fn timed_wait_advances_clock_by_timeout() {
        let start = Instant::now();
        let mutex = Mutex::new(());
        let condvar = Condvar::new();

        timed_wait(Duration::from_millis(1), |timeout| {
            drop(
                condvar
                    .wait_timeout_while(mutex.lock().unwrap(), timeout, |_| true)
                    .unwrap(),
            );
        });

        assert_eq!(start.elapsed(), Duration::from_millis(1));
    }

    #[test]
    fn timed_wait_ended_early_advances_clock_by_wait_time() {
        let start = Instant::now();

        timed_wait(Duration::from_secs(60), |_| {});

        assert!(start.elapsed() < Duration::from_secs(60));
    }
}
