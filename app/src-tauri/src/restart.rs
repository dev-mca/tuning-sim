//! Decides whether a crashed simcore is started again (ADR 0009, addendum).

use std::collections::VecDeque;
use std::time::{Duration, Instant};

/// Allows a limited number of restarts per time window: a one-off crash is repaired silently,
/// a simcore that crashes again and again is reported instead of being restarted forever.
pub struct RestartLimiter {
    max_restarts: usize,
    window: Duration,
    restarts: VecDeque<Instant>,
}

impl RestartLimiter {
    pub fn new(max_restarts: usize, window: Duration) -> Self {
        Self {
            max_restarts,
            window,
            restarts: VecDeque::new(),
        }
    }

    /// True if another restart is allowed at `now`; it is then counted. `now` is a parameter so
    /// that tests need no waiting.
    pub fn allow(&mut self, now: Instant) -> bool {
        while let Some(&oldest) = self.restarts.front() {
            if now.duration_since(oldest) < self.window {
                break;
            }
            self.restarts.pop_front();
        }
        if self.restarts.len() >= self.max_restarts {
            return false;
        }
        self.restarts.push_back(now);
        true
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const WINDOW: Duration = Duration::from_secs(60);

    #[test]
    fn refuses_more_restarts_than_allowed_within_the_window() {
        let start = Instant::now();
        let mut limiter = RestartLimiter::new(2, WINDOW);
        assert!(limiter.allow(start));
        assert!(limiter.allow(start + Duration::from_secs(1)));
        assert!(!limiter.allow(start + Duration::from_secs(59)));
    }

    #[test]
    fn forgets_restarts_that_are_older_than_the_window() {
        let start = Instant::now();
        let mut limiter = RestartLimiter::new(1, WINDOW);
        assert!(limiter.allow(start));
        assert!(limiter.allow(start + WINDOW));
        assert!(!limiter.allow(start + WINDOW + Duration::from_secs(1)));
    }
}
