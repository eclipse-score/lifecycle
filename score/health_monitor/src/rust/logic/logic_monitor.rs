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

use crate::common::{abort_on_internal_error, Instant, Monitor, MonitorEvalHandle, MonitorEvaluator, PhantomUnsync};
use crate::error::ErrorCode;
use crate::log::{error, warn, ScoreDebug};
use crate::logic::logic_state::LogicState;
use crate::protected_memory::ProtectedMemoryAllocator;
use crate::tag::{MonitorTag, MonitorTagView, StateTag, StateTagView};
use core::hash::Hash;
use core::marker::PhantomData;
use std::sync::Arc;

/// Internal OK state representation.
pub(super) const OK_STATE: u8 = 0;

/// Logic evaluation errors.
#[repr(u8)]
#[derive(Debug, PartialEq, Eq, Clone, Copy, Hash, ScoreDebug)]
pub(crate) enum LogicEvaluationError {
    /// State is unknown or cannot be determined.
    InvalidState = OK_STATE + 1,
    /// Transition is invalid.
    InvalidTransition,
    /// Unknown error.
    UnmappedError,
}

impl From<LogicEvaluationError> for u8 {
    fn from(value: LogicEvaluationError) -> Self {
        value as u8
    }
}

impl From<LogicEvaluationError> for ErrorCode {
    fn from(value: LogicEvaluationError) -> Self {
        match value {
            LogicEvaluationError::InvalidState | LogicEvaluationError::UnmappedError => ErrorCode::InvalidState,
            LogicEvaluationError::InvalidTransition => ErrorCode::InvalidTransition,
        }
    }
}

impl TryFrom<u8> for LogicEvaluationError {
    type Error = ();

    fn try_from(value: u8) -> Result<Self, Self::Error> {
        const INVALID_STATE: u8 = LogicEvaluationError::InvalidState as u8;
        const INVALID_TRANSITION: u8 = LogicEvaluationError::InvalidTransition as u8;
        const UNMAPPED_ERROR: u8 = LogicEvaluationError::UnmappedError as u8;
        match value {
            INVALID_STATE => Ok(LogicEvaluationError::InvalidState),
            INVALID_TRANSITION => Ok(LogicEvaluationError::InvalidTransition),
            UNMAPPED_ERROR => Ok(LogicEvaluationError::UnmappedError),
            _ => Err(()),
        }
    }
}

/// Node containing state data.
#[derive(Debug)]
struct StateNode {
    tag: StateTag,
    allowed_targets: Vec<StateTag>,
}

/// Builder for [`LogicMonitor`].
#[derive(Debug)]
pub struct LogicMonitorBuilder {
    /// Starting state.
    initial_state: StateTag,

    /// State graph: each state with its allowed transition targets, in insertion order.
    state_graph: Vec<StateNode>,
}

impl LogicMonitorBuilder {
    /// Create a new [`LogicMonitorBuilder`].
    ///
    /// - `initial_state` - starting point.
    pub fn new<'a>(initial_state: impl Into<StateTagView<'a>>) -> Self {
        Self {
            initial_state: StateTag::new(initial_state),
            state_graph: Vec::new(),
        }
    }

    /// Add state along with allowed transitions.
    /// A state added twice makes the health monitor build fail.
    pub fn add_state<'a>(mut self, state: impl Into<StateTagView<'a>>, allowed_targets: &[StateTagView<'_>]) -> Self {
        self.add_state_internal(state.into(), allowed_targets);
        self
    }

    /// Build the [`LogicMonitor`].
    ///
    /// - `monitor_tag` - tag of this monitor.
    /// - `_allocator` - protected memory allocator.
    pub(crate) fn build(
        self,
        monitor_tag: MonitorTag,
        _allocator: &ProtectedMemoryAllocator,
    ) -> Result<LogicMonitor, ErrorCode> {
        // Check number of states.
        if self.state_graph.is_empty() {
            error!(
                "Logic monitor {:?} No states have been added. LogicMonitor cannot be created.",
                monitor_tag
            );
            return Err(ErrorCode::InvalidArgument);
        }

        // Check each state is defined once, so a state index names one node.
        for (index, node) in self.state_graph.iter().enumerate() {
            if self.state_graph[..index].iter().any(|other| other.tag == node.tag) {
                error!(
                    "Logic monitor {:?} State {:?} is defined more than once.",
                    monitor_tag, node.tag
                );
                return Err(ErrorCode::InvalidArgument);
            }
        }

        // Check transitions are between defined states.
        for node in self.state_graph.iter() {
            for allowed_target in node.allowed_targets.iter() {
                if !self.state_graph.iter().any(|other| other.tag == *allowed_target) {
                    error!(
                        "Logic monitor {:?} Undefined target state. Origin: {:?}, target: {:?}",
                        monitor_tag, node.tag, allowed_target
                    );
                    return Err(ErrorCode::InvalidArgument);
                }
            }
        }

        // Check initial state is defined, determine initial state index.
        let Some(initial_state_index) = self.state_graph.iter().position(|node| node.tag == self.initial_state) else {
            error!(
                "Logic monitor {:?} Undefined requested initial state: {:?}",
                monitor_tag, self.initial_state
            );
            return Err(ErrorCode::InvalidArgument);
        };

        let inner = Arc::new(LogicMonitorInner::new(
            monitor_tag,
            initial_state_index,
            self.state_graph,
        ));
        Ok(LogicMonitor::new(inner))
    }

    // FFI internals.

    pub(crate) fn add_state_internal(&mut self, state: StateTagView<'_>, allowed_targets: &[StateTagView<'_>]) {
        let allowed_targets = allowed_targets.iter().map(|target| StateTag::new(*target)).collect();
        self.state_graph.push(StateNode {
            tag: StateTag::new(state),
            allowed_targets,
        });
    }
}

/// Logic monitor.
pub struct LogicMonitor {
    inner: Arc<LogicMonitorInner>,
    _unsync: PhantomUnsync,
}

impl LogicMonitor {
    /// Create a new [`LogicMonitor`] instance.
    fn new(inner: Arc<LogicMonitorInner>) -> Self {
        Self {
            inner,
            _unsync: PhantomData,
        }
    }

    /// Perform transition to a new state.
    /// On success, current state is returned.
    pub fn transition<'a>(&self, state: impl Into<StateTagView<'a>>) -> Result<StateTagView<'_>, ErrorCode> {
        self.inner.transition(state.into()).map_err(ErrorCode::from)
    }

    /// Current monitor state.
    pub fn state(&self) -> Result<StateTagView<'_>, ErrorCode> {
        self.inner.state().map_err(ErrorCode::from)
    }

    /// Tag of this monitor, as given to the health monitor builder.
    pub fn tag(&self) -> MonitorTagView<'_> {
        self.inner.monitor_tag.view()
    }
}

impl Monitor for LogicMonitor {
    fn get_eval_handle(&self) -> MonitorEvalHandle {
        MonitorEvalHandle::new(Arc::clone(&self.inner))
    }
}

struct LogicMonitorInner {
    /// Tag of this monitor.
    monitor_tag: MonitorTag,

    /// Current logic state.
    logic_state: LogicState,

    /// State graph.
    /// Contains state and allowed targets.
    state_graph: Vec<StateNode>,
}

impl MonitorEvaluator for LogicMonitorInner {
    fn evaluate(&self, _hmon_starting_point: Instant) -> bool {
        let snapshot = self.logic_state.snapshot();
        if let Err(error) = snapshot.monitor_status() {
            warn!(
                "Logic monitor {:?} Logic monitor error observed: {:?}",
                self.monitor_tag, error
            );
            return false;
        }
        true
    }
}

impl LogicMonitorInner {
    fn new(monitor_tag: MonitorTag, initial_state_index: usize, state_graph: Vec<StateNode>) -> Self {
        let logic_state = LogicState::new(initial_state_index);
        LogicMonitorInner {
            monitor_tag,
            logic_state,
            state_graph,
        }
    }

    fn find_node_by_index(&self, state_index: usize) -> &StateNode {
        match self.state_graph.get(state_index) {
            Some(node) => node,
            // The builder checks the initial index, and a transition stores only an index that it found in the graph.
            // Only corrupted memory leads here.
            None => abort_on_internal_error("Logic monitor state index is outside the state graph"),
        }
    }

    fn find_index_by_tag(&self, state_tag: StateTagView<'_>) -> usize {
        for (index, state_node) in self.state_graph.iter().enumerate() {
            if state_node.tag == state_tag {
                return index;
            }
        }

        // The builder checks that every allowed target is a state of the graph.
        abort_on_internal_error("Logic monitor target state is not in the state graph")
    }

    fn transition(&self, target_state: StateTagView<'_>) -> Result<StateTagView<'_>, LogicEvaluationError> {
        // Load current monitor state.
        let mut snapshot = self.logic_state.snapshot();

        // Disallow operation in erroneous state.
        if snapshot.monitor_status().is_err() {
            warn!(
                "Logic monitor {:?} Current logic monitor state cannot be determined",
                self.monitor_tag
            );
            return Err(LogicEvaluationError::InvalidState);
        }

        // Get name and allowed targets of current state.
        let current_state_index = snapshot.current_state_index();
        let current_state_node = self.find_node_by_index(current_state_index);

        // Check transition to a target state is valid.
        if !current_state_node
            .allowed_targets
            .iter()
            .any(|allowed_target| *allowed_target == target_state)
        {
            // Move to `InvalidTransition` if requested target state is not known.
            let error = LogicEvaluationError::InvalidTransition;
            snapshot.set_monitor_status(error);
            let _ = self.logic_state.swap(snapshot);
            // Publish the failure before logging it, so the worker does not wait for the log backend to see it.
            warn!(
                "Logic monitor {:?} Requested state transition is invalid: {:?} -> {:?}",
                self.monitor_tag, current_state_node.tag, target_state
            );
            return Err(error);
        }

        // Find index of target state, then change current state.
        let target_state_index = self.find_index_by_tag(target_state);
        snapshot.set_current_state_index(target_state_index);
        let _ = self.logic_state.swap(snapshot);

        Ok(self.find_node_by_index(target_state_index).tag.view())
    }

    fn state(&self) -> Result<StateTagView<'_>, LogicEvaluationError> {
        // Load current monitor state.
        let snapshot = self.logic_state.snapshot();

        // Disallow operation in erroneous state.
        if snapshot.monitor_status().is_err() {
            warn!(
                "Logic monitor {:?} Current logic monitor state cannot be determined",
                self.monitor_tag
            );
            return Err(LogicEvaluationError::InvalidState);
        }

        // Find current state.
        Ok(self.find_node_by_index(snapshot.current_state_index()).tag.view())
    }
}

#[score_testing_macros::test_mod_with_log]
#[cfg(all(test, not(loom)))]
mod tests {
    use crate::common::{Instant, MonitorEvaluator};
    use crate::death_test::assert_aborts;
    use crate::error::ErrorCode;
    use crate::logic::logic_state::LogicStateSnapshot;
    use crate::logic::{LogicMonitor, LogicMonitorBuilder};
    use crate::protected_memory::ProtectedMemoryAllocator;
    use crate::tag::{MonitorTag, StateTagView};

    #[test]
    fn logic_monitor_builder_new_succeeds() {
        let initial_state = StateTagView::new("initial");
        let builder = LogicMonitorBuilder::new(initial_state);
        assert_eq!(builder.initial_state, initial_state);
        assert!(builder.state_graph.is_empty())
    }

    #[test]
    fn logic_monitor_builder_build_succeeds() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::new("logic_monitor");
        let from_state = StateTagView::new("from");
        let to_state = StateTagView::new("to");
        let result = LogicMonitorBuilder::new(from_state)
            .add_state(from_state, &[to_state])
            .add_state(to_state, &[])
            .build(monitor_tag, &allocator);
        assert!(result.is_ok());
    }

    #[test]
    fn logic_monitor_builder_build_no_states() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::new("logic_monitor");
        let initial_state = StateTagView::new("initial");
        let result = LogicMonitorBuilder::new(initial_state).build(monitor_tag, &allocator);
        assert!(result.is_err_and(|e| e == ErrorCode::InvalidArgument));
    }

    #[test]
    fn logic_monitor_builder_build_undefined_target() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::new("logic_monitor");
        let from_state = StateTagView::new("from");
        let to_state = StateTagView::new("to");
        let result = LogicMonitorBuilder::new(from_state)
            .add_state(from_state, &[to_state])
            .build(monitor_tag, &allocator);
        assert!(result.is_err_and(|e| e == ErrorCode::InvalidArgument));
    }

    #[test]
    fn logic_monitor_builder_build_undefined_initial_state() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::new("logic_monitor");
        let initial_state = StateTagView::new("initial");
        let from_state = StateTagView::new("from");
        let to_state = StateTagView::new("to");
        let result = LogicMonitorBuilder::new(initial_state)
            .add_state(from_state, &[to_state])
            .add_state(to_state, &[])
            .build(monitor_tag, &allocator);
        assert!(result.is_err_and(|e| e == ErrorCode::InvalidArgument));
    }

    #[test]
    fn logic_monitor_builder_build_repeated_state_with_equal_targets() {
        let allocator = ProtectedMemoryAllocator {};
        let state1 = StateTagView::new("state1");
        let state2 = StateTagView::new("state2");
        let result = LogicMonitorBuilder::new(state1)
            .add_state(state1, &[state2])
            .add_state(state1, &[state2])
            .add_state(state2, &[state1])
            .build(MonitorTag::new("logic_monitor"), &allocator);
        assert!(result.is_err_and(|e| e == ErrorCode::InvalidArgument));
    }

    #[test]
    fn logic_monitor_builder_build_repeated_state_with_different_targets() {
        let allocator = ProtectedMemoryAllocator {};
        let state1 = StateTagView::new("state1");
        let state2 = StateTagView::new("state2");
        let result = LogicMonitorBuilder::new(state1)
            .add_state(state1, &[state2])
            .add_state(state2, &[state1])
            .add_state(state1, &[state1])
            .build(MonitorTag::new("logic_monitor"), &allocator);
        assert!(result.is_err_and(|e| e == ErrorCode::InvalidArgument));
    }

    #[test]
    fn logic_monitor_builder_build_initial_state_is_not_the_first_node() {
        let allocator = ProtectedMemoryAllocator {};
        let state1 = StateTagView::new("state1");
        let state2 = StateTagView::new("state2");
        let state3 = StateTagView::new("state3");
        let monitor = LogicMonitorBuilder::new(state3)
            .add_state(state1, &[state2])
            .add_state(state2, &[state3])
            .add_state(state3, &[state1])
            .build(MonitorTag::new("logic_monitor"), &allocator)
            .unwrap();
        assert!(monitor.state().is_ok_and(|state| state == state3));
    }

    #[test]
    fn logic_monitor_transition_succeeds() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::new("logic_monitor");
        let from_state = StateTagView::new("from");
        let to_state = StateTagView::new("to");
        let monitor = LogicMonitorBuilder::new(from_state)
            .add_state(from_state, &[to_state])
            .add_state(to_state, &[])
            .build(monitor_tag, &allocator)
            .unwrap();

        let result = monitor.transition(to_state);
        assert!(result.is_ok_and(|s| s == to_state));
    }

    #[test]
    fn logic_monitor_transition_unknown_node() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::new("logic_monitor");
        let from_state = StateTagView::new("from");
        let to_state = StateTagView::new("to");
        let monitor = LogicMonitorBuilder::new(from_state)
            .add_state(from_state, &[to_state])
            .add_state(to_state, &[])
            .build(monitor_tag, &allocator)
            .unwrap();

        let result = monitor.transition(StateTagView::new("unknown"));
        assert!(result.is_err_and(|e| e == ErrorCode::InvalidTransition));
    }

    #[test]
    fn logic_monitor_transition_indeterminate_current_state() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::new("logic_monitor");
        let from_state = StateTagView::new("from");
        let to_state = StateTagView::new("to");
        let monitor = LogicMonitorBuilder::new(from_state)
            .add_state(from_state, &[to_state])
            .add_state(to_state, &[])
            .build(monitor_tag, &allocator)
            .unwrap();

        // Trying to transition into unknown state causes monitor to move into indeterminate state.
        let _ = monitor.transition(StateTagView::new("unknown"));

        // Try to move to known state.
        let result = monitor.transition(to_state);
        assert!(result.is_err_and(|e| e == ErrorCode::InvalidState));
    }

    #[test]
    fn logic_monitor_transition_invalid_transition() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::new("logic_monitor");
        let state1 = StateTagView::new("state1");
        let state2: StateTagView = StateTagView::new("state2");
        let state3 = StateTagView::new("state3");
        let monitor = LogicMonitorBuilder::new(state1)
            .add_state(state1, &[state2])
            .add_state(state2, &[state3])
            .add_state(state3, &[])
            .build(monitor_tag, &allocator)
            .unwrap();

        let result = monitor.transition(state3);
        assert!(result.is_err_and(|e| e == ErrorCode::InvalidTransition));
    }

    #[test]
    fn logic_monitor_state_succeeds() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::new("logic_monitor");
        let state1 = StateTagView::new("state1");
        let state2: StateTagView = StateTagView::new("state2");
        let state3 = StateTagView::new("state3");
        let monitor = LogicMonitorBuilder::new(state1)
            .add_state(state1, &[state2])
            .add_state(state2, &[state3])
            .add_state(state3, &[])
            .build(monitor_tag, &allocator)
            .unwrap();

        // Check state, perform transition to the next one.
        let result = monitor.state();
        assert!(result.is_ok_and(|s| s == state1));

        let _ = monitor.transition(state2);
        let result = monitor.state();
        assert!(result.is_ok_and(|s| s == state2));

        let _ = monitor.transition(state3);
        let result = monitor.state();
        assert!(result.is_ok_and(|s| s == state3));
    }

    #[test]
    fn logic_monitor_state_indeterminate_current_state() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::new("logic_monitor");
        let from_state = StateTagView::new("from");
        let to_state = StateTagView::new("to");
        let monitor = LogicMonitorBuilder::new(from_state)
            .add_state(from_state, &[to_state])
            .add_state(to_state, &[])
            .build(monitor_tag, &allocator)
            .unwrap();

        // Trying to transition into unknown state causes monitor to move into indeterminate state.
        let _ = monitor.transition(StateTagView::new("unknown"));

        // Try to check state.
        let result = monitor.state();
        assert!(result.is_err_and(|e| e == ErrorCode::InvalidState));
    }

    /// Returns a monitor with two states and a current state index of 2.
    fn build_with_state_index_outside_the_graph() -> LogicMonitor {
        let allocator = ProtectedMemoryAllocator {};
        let from_state = StateTagView::new("from");
        let to_state = StateTagView::new("to");
        let monitor = LogicMonitorBuilder::new(from_state)
            .add_state(from_state, &[to_state])
            .add_state(to_state, &[])
            .build(MonitorTag::new("logic_monitor"), &allocator)
            .unwrap();
        let _ = monitor.inner.logic_state.swap(LogicStateSnapshot::new(2));
        monitor
    }

    #[test]
    #[cfg_attr(miri, ignore)] // Miri cannot start a process.
    fn logic_monitor_transition_with_a_state_index_outside_the_graph_aborts() {
        assert_aborts(
            "logic::logic_monitor::tests::logic_monitor_transition_with_a_state_index_outside_the_graph_aborts",
            || {
                let monitor = build_with_state_index_outside_the_graph();
                let _ = monitor.transition(StateTagView::new("to"));
            },
        );
    }

    #[test]
    #[cfg_attr(miri, ignore)] // Miri cannot start a process.
    fn logic_monitor_state_with_a_state_index_outside_the_graph_aborts() {
        assert_aborts(
            "logic::logic_monitor::tests::logic_monitor_state_with_a_state_index_outside_the_graph_aborts",
            || {
                let monitor = build_with_state_index_outside_the_graph();
                let _ = monitor.state();
            },
        );
    }

    #[test]
    fn logic_monitor_evaluate_succeeds() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::new("logic_monitor");
        let from_state = StateTagView::new("from");
        let to_state = StateTagView::new("to");
        let monitor = LogicMonitorBuilder::new(from_state)
            .add_state(from_state, &[to_state])
            .add_state(to_state, &[])
            .build(monitor_tag, &allocator)
            .unwrap();
        let hmon_starting_point = Instant::now();

        assert!(monitor.inner.evaluate(hmon_starting_point));

        let _ = monitor.transition(to_state);

        assert!(monitor.inner.evaluate(hmon_starting_point));
    }

    #[test]
    fn logic_monitor_evaluate_invalid_state() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::new("logic_monitor");
        let from_state = StateTagView::new("from");
        let to_state = StateTagView::new("to");
        let monitor = LogicMonitorBuilder::new(from_state)
            .add_state(from_state, &[to_state])
            .add_state(to_state, &[])
            .build(MonitorTag::new(&monitor_tag), &allocator)
            .unwrap();
        let hmon_starting_point = Instant::now();

        assert!(monitor.inner.evaluate(hmon_starting_point));

        let _ = monitor.transition(StateTagView::new("unknown"));

        assert!(!monitor.inner.evaluate(hmon_starting_point));
    }

    #[test]
    fn logic_monitor_evaluate_invalid_transition() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::new("logic_monitor");
        let state1 = StateTagView::new("state1");
        let state2: StateTagView = StateTagView::new("state2");
        let state3 = StateTagView::new("state3");
        let monitor = LogicMonitorBuilder::new(state1)
            .add_state(state1, &[state2])
            .add_state(state2, &[state3])
            .add_state(state3, &[])
            .build(MonitorTag::new(&monitor_tag), &allocator)
            .unwrap();
        let hmon_starting_point = Instant::now();

        assert!(monitor.inner.evaluate(hmon_starting_point));

        let _ = monitor.transition(state3);

        assert!(!monitor.inner.evaluate(hmon_starting_point));
    }
}

#[cfg(all(test, loom))]
mod loom_tests {
    use crate::common::{Instant, Monitor, MonitorEvaluator};
    use crate::error::ErrorCode;
    use crate::logic::{LogicMonitor, LogicMonitorBuilder};
    use crate::protected_memory::ProtectedMemoryAllocator;
    use crate::tag::{MonitorTag, StateTagView};
    use loom::thread::spawn;

    // The spawned thread evaluates and the main thread reports, because loom compares a write only with the last access.
    // A report loads the state before it writes.
    // On the spawned thread, that load would hide the earlier load of the evaluation, and loom would run one order only.

    /// Creates a monitor in "state1", which can move to "state2" and back.
    fn create_monitor() -> LogicMonitor {
        let state1 = StateTagView::new("state1");
        let state2 = StateTagView::new("state2");
        LogicMonitorBuilder::new(state1)
            .add_state(state1, &[state2])
            .add_state(state2, &[state1])
            .build(MonitorTag::new("logic_monitor"), &ProtectedMemoryAllocator {})
            .unwrap()
    }

    #[test]
    fn logic_monitor_transition_evaluate_valid() {
        loom::model(|| {
            let monitor = create_monitor();
            let eval_handle = monitor.get_eval_handle();
            let hmon_starting_point = Instant::now();

            let evaluation = spawn(move || eval_handle.evaluate(hmon_starting_point));

            assert!(monitor.transition("state2").is_ok());

            assert!(evaluation.join().unwrap());
            assert!(monitor.get_eval_handle().evaluate(hmon_starting_point));
        });
    }

    #[test]
    fn logic_monitor_transition_evaluate_invalid() {
        loom::model(|| {
            let monitor = create_monitor();
            let eval_handle = monitor.get_eval_handle();
            let hmon_starting_point = Instant::now();

            let evaluation = spawn(move || eval_handle.evaluate(hmon_starting_point));

            let result = monitor.transition("unknown").map(|_| ());
            assert_eq!(result, Err(ErrorCode::InvalidTransition));

            // The transition can come after this evaluation.
            let _ = evaluation.join().unwrap();
            assert!(!monitor.get_eval_handle().evaluate(hmon_starting_point));
        });
    }
}
