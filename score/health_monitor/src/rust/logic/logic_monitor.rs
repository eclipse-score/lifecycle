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

use crate::common::{Monitor, MonitorEvalHandle, MonitorEvaluator, PhantomUnsync};
use crate::health_monitor::HealthMonitorError;
use crate::log::{error, warn, ScoreDebug};
use crate::logic::logic_state::LogicState;
use crate::protected_memory::ProtectedMemoryAllocator;
use crate::tag::{MonitorTag, StateTag};
use core::hash::Hash;
use core::marker::PhantomData;
use std::sync::Arc;
use std::time::Instant;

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

impl From<LogicEvaluationError> for HealthMonitorError {
    fn from(value: LogicEvaluationError) -> Self {
        match value {
            LogicEvaluationError::InvalidTransition => HealthMonitorError::InvalidTransition,
            // `transition` and `state` return `InvalidState` for any stored status that is not
            // a transition failure, so `UnmappedError` is not seen by callers.
            LogicEvaluationError::InvalidState | LogicEvaluationError::UnmappedError => {
                HealthMonitorError::InvalidState
            },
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
    pub fn new(initial_state: StateTag) -> Self {
        Self {
            initial_state,
            state_graph: Vec::new(),
        }
    }

    /// Add state along with allowed transitions.
    /// A state added twice makes the health monitor build fail.
    pub fn add_state(mut self, state: StateTag, allowed_targets: &[StateTag]) -> Self {
        self.add_state_internal(state, allowed_targets);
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
    ) -> Result<LogicMonitor, HealthMonitorError> {
        // Check number of states.
        if self.state_graph.is_empty() {
            error!(
                "Logic monitor {:?} No states have been added. LogicMonitor cannot be created.",
                monitor_tag
            );
            return Err(HealthMonitorError::InvalidArgument);
        }

        // Check each state is defined once, so a state index names one node.
        for (index, node) in self.state_graph.iter().enumerate() {
            if self.state_graph[..index].iter().any(|other| other.tag == node.tag) {
                error!(
                    "Logic monitor {:?} State {:?} is defined more than once.",
                    monitor_tag, node.tag
                );
                return Err(HealthMonitorError::InvalidArgument);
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
                    return Err(HealthMonitorError::InvalidArgument);
                }
            }
        }

        // Check initial state is defined, determine initial state index.
        let Some(initial_state_index) = self.state_graph.iter().position(|node| node.tag == self.initial_state) else {
            error!(
                "Logic monitor {:?} Undefined requested initial state: {:?}",
                monitor_tag, self.initial_state
            );
            return Err(HealthMonitorError::InvalidArgument);
        };

        let inner = Arc::new(LogicMonitorInner::new(
            monitor_tag,
            initial_state_index,
            self.state_graph,
        ));
        Ok(LogicMonitor::new(inner))
    }

    // FFI internals.

    pub(crate) fn add_state_internal(&mut self, state: StateTag, allowed_targets: &[StateTag]) {
        self.state_graph.push(StateNode {
            tag: state,
            allowed_targets: allowed_targets.to_vec(),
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
    pub fn transition(&self, state: StateTag) -> Result<StateTag, HealthMonitorError> {
        self.inner.transition(state).map_err(HealthMonitorError::from)
    }

    /// Current monitor state.
    pub fn state(&self) -> Result<StateTag, HealthMonitorError> {
        self.inner.state().map_err(HealthMonitorError::from)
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

    fn find_node_by_index(&self, state_index: usize) -> Result<&StateNode, LogicEvaluationError> {
        match self.state_graph.get(state_index) {
            Some(node) => Ok(node),
            None => Err(LogicEvaluationError::InvalidState),
        }
    }

    fn find_index_by_tag(&self, state_tag: StateTag) -> Result<usize, LogicEvaluationError> {
        for (index, state_node) in self.state_graph.iter().enumerate() {
            if state_node.tag == state_tag {
                return Ok(index);
            }
        }

        Err(LogicEvaluationError::InvalidState)
    }

    fn transition(&self, target_state: StateTag) -> Result<StateTag, LogicEvaluationError> {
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
        let current_state_node = self.find_node_by_index(current_state_index)?;

        // Check transition to a target state is valid.
        if !current_state_node.allowed_targets.contains(&target_state) {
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
        let target_state_index = self.find_index_by_tag(target_state)?;
        snapshot.set_current_state_index(target_state_index);
        let _ = self.logic_state.swap(snapshot);

        Ok(target_state)
    }

    fn state(&self) -> Result<StateTag, LogicEvaluationError> {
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
        self.find_node_by_index(snapshot.current_state_index())
            .map(|node| node.tag)
    }
}

#[score_testing_macros::test_mod_with_log]
#[cfg(all(test, not(loom)))]
mod tests {
    use crate::common::MonitorEvaluator;
    use crate::health_monitor::HealthMonitorError;
    use crate::logic::LogicMonitorBuilder;
    use crate::protected_memory::ProtectedMemoryAllocator;
    use crate::tag::{MonitorTag, StateTag};
    use std::time::Instant;

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__lg_initial")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that a new builder keeps the initial state and has no states.")]
    #[test]
    fn logic_monitor_builder_new_succeeds() {
        let initial_state = StateTag::from("initial");
        let builder = LogicMonitorBuilder::new(initial_state);
        assert_eq!(builder.initial_state, initial_state);
        assert!(builder.state_graph.is_empty())
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__lg_initial")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that a valid graph builds a monitor.")]
    #[test]
    fn logic_monitor_builder_build_succeeds() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::from("logic_monitor");
        let from_state = StateTag::from("from");
        let to_state = StateTag::from("to");
        let result = LogicMonitorBuilder::new(from_state)
            .add_state(from_state, &[to_state])
            .add_state(to_state, &[])
            .build(monitor_tag, &allocator);
        assert!(result.is_ok());
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__lg_cfg_no_state")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a builder without states fails to build.")]
    #[test]
    fn logic_monitor_builder_build_no_states() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::from("logic_monitor");
        let initial_state = StateTag::from("initial");
        let result = LogicMonitorBuilder::new(initial_state).build(monitor_tag, &allocator);
        assert!(result.is_err_and(|e| e == HealthMonitorError::InvalidArgument));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__lg_cfg_undef_target")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that a state that lists a target without a node fails with InvalidArgument.")]
    #[test]
    fn logic_monitor_builder_build_undefined_target() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::from("logic_monitor");
        let from_state = StateTag::from("from");
        let to_state = StateTag::from("to");
        let result = LogicMonitorBuilder::new(from_state)
            .add_state(from_state, &[to_state])
            .build(monitor_tag, &allocator);
        assert!(result.is_err_and(|e| e == HealthMonitorError::InvalidArgument));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__lg_cfg_no_initial")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that an initial state without a node fails with InvalidArgument.")]
    #[test]
    fn logic_monitor_builder_build_undefined_initial_state() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::from("logic_monitor");
        let initial_state = StateTag::from("initial");
        let from_state = StateTag::from("from");
        let to_state = StateTag::from("to");
        let result = LogicMonitorBuilder::new(initial_state)
            .add_state(from_state, &[to_state])
            .add_state(to_state, &[])
            .build(monitor_tag, &allocator);
        assert!(result.is_err_and(|e| e == HealthMonitorError::InvalidArgument));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__state_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that two nodes with the same state and the same targets fail with InvalidArgument.")]
    #[test]
    fn logic_monitor_builder_build_repeated_state_with_equal_targets() {
        let allocator = ProtectedMemoryAllocator {};
        let state1 = StateTag::from("state1");
        let state2 = StateTag::from("state2");
        let result = LogicMonitorBuilder::new(state1)
            .add_state(state1, &[state2])
            .add_state(state1, &[state2])
            .add_state(state2, &[state1])
            .build(MonitorTag::from("logic_monitor"), &allocator);
        assert!(result.is_err_and(|e| e == HealthMonitorError::InvalidArgument));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__state_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that two nodes with the same state and different targets fail with InvalidArgument.")]
    #[test]
    fn logic_monitor_builder_build_repeated_state_with_different_targets() {
        let allocator = ProtectedMemoryAllocator {};
        let state1 = StateTag::from("state1");
        let state2 = StateTag::from("state2");
        let result = LogicMonitorBuilder::new(state1)
            .add_state(state1, &[state2])
            .add_state(state2, &[state1])
            .add_state(state1, &[state1])
            .build(MonitorTag::from("logic_monitor"), &allocator);
        assert!(result.is_err_and(|e| e == HealthMonitorError::InvalidArgument));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__lg_initial")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that the initial state can be any node and not only the first one.")]
    #[test]
    fn logic_monitor_builder_build_initial_state_is_not_the_first_node() {
        let allocator = ProtectedMemoryAllocator {};
        let state1 = StateTag::from("state1");
        let state2 = StateTag::from("state2");
        let state3 = StateTag::from("state3");
        let monitor = LogicMonitorBuilder::new(state3)
            .add_state(state1, &[state2])
            .add_state(state2, &[state3])
            .add_state(state3, &[state1])
            .build(MonitorTag::from("logic_monitor"), &allocator)
            .unwrap();
        assert_eq!(monitor.state(), Ok(state3));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__lg_invalid_trans")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that a transition to a listed target returns the target.")]
    #[test]
    fn logic_monitor_transition_succeeds() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::from("logic_monitor");
        let from_state = StateTag::from("from");
        let to_state = StateTag::from("to");
        let monitor = LogicMonitorBuilder::new(from_state)
            .add_state(from_state, &[to_state])
            .add_state(to_state, &[])
            .build(monitor_tag, &allocator)
            .unwrap();

        let result = monitor.transition(to_state);
        assert!(result.is_ok_and(|s| s == to_state));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__lg_unknown_state")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that a transition to a state that the graph does not have fails with InvalidTransition.")]
    #[test]
    fn logic_monitor_transition_unknown_node() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::from("logic_monitor");
        let from_state = StateTag::from("from");
        let to_state = StateTag::from("to");
        let monitor = LogicMonitorBuilder::new(from_state)
            .add_state(from_state, &[to_state])
            .add_state(to_state, &[])
            .build(monitor_tag, &allocator)
            .unwrap();

        let result = monitor.transition(StateTag::from("unknown"));
        assert!(result.is_err_and(|e| e == HealthMonitorError::InvalidTransition));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__lg_invalid_trans, comp_req__health_monitor__lg_unknown_state")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that a failed monitor rejects a further transition with InvalidState.")]
    #[test]
    fn logic_monitor_transition_indeterminate_current_state() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::from("logic_monitor");
        let from_state = StateTag::from("from");
        let to_state = StateTag::from("to");
        let monitor = LogicMonitorBuilder::new(from_state)
            .add_state(from_state, &[to_state])
            .add_state(to_state, &[])
            .build(monitor_tag, &allocator)
            .unwrap();

        // Trying to transition into unknown state causes monitor to move into indeterminate state.
        let _ = monitor.transition(StateTag::from("unknown"));

        // Try to move to known state.
        let result = monitor.transition(to_state);
        assert!(result.is_err_and(|e| e == HealthMonitorError::InvalidState));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__lg_invalid_trans")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a state of the graph that the current state does not list fails with InvalidTransition.")]
    #[test]
    fn logic_monitor_transition_invalid_transition() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::from("logic_monitor");
        let state1 = StateTag::from("state1");
        let state2: StateTag = StateTag::from("state2");
        let state3 = StateTag::from("state3");
        let monitor = LogicMonitorBuilder::new(state1)
            .add_state(state1, &[state2])
            .add_state(state2, &[state3])
            .add_state(state3, &[])
            .build(monitor_tag, &allocator)
            .unwrap();

        let result = monitor.transition(state3);
        assert!(result.is_err_and(|e| e == HealthMonitorError::InvalidTransition));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__lg_invalid_trans")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "equivalence-classes")]
    // #[record_property("Description", "Check that the chain state1, state2, state3 follows the graph and the state reads each step.")]
    #[test]
    fn logic_monitor_state_succeeds() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::from("logic_monitor");
        let state1 = StateTag::from("state1");
        let state2: StateTag = StateTag::from("state2");
        let state3 = StateTag::from("state3");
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

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__lg_invalid_trans, comp_req__health_monitor__lg_unknown_state")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that reading the state fails with InvalidState after a transition to an unconfigured state.")]
    #[test]
    fn logic_monitor_state_indeterminate_current_state() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::from("logic_monitor");
        let from_state = StateTag::from("from");
        let to_state = StateTag::from("to");
        let monitor = LogicMonitorBuilder::new(from_state)
            .add_state(from_state, &[to_state])
            .add_state(to_state, &[])
            .build(monitor_tag, &allocator)
            .unwrap();

        // Trying to transition into unknown state causes monitor to move into indeterminate state.
        let _ = monitor.transition(StateTag::from("unknown"));

        // Try to check state.
        let result = monitor.state();
        assert!(result.is_err_and(|e| e == HealthMonitorError::InvalidState));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__lg_invalid_trans, comp_req__health_monitor__lg_unknown_state, comp_req__health_monitor__detect_latency")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that evaluate passes for a healthy monitor before and after a valid transition.")]
    #[test]
    fn logic_monitor_evaluate_succeeds() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::from("logic_monitor");
        let from_state = StateTag::from("from");
        let to_state = StateTag::from("to");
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

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__lg_invalid_trans, comp_req__health_monitor__lg_unknown_state, comp_req__health_monitor__detect_latency")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that evaluate fails after a transition to an unconfigured state.")]
    #[test]
    fn logic_monitor_evaluate_invalid_state() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::from("logic_monitor");
        let from_state = StateTag::from("from");
        let to_state = StateTag::from("to");
        let monitor = LogicMonitorBuilder::new(from_state)
            .add_state(from_state, &[to_state])
            .add_state(to_state, &[])
            .build(monitor_tag, &allocator)
            .unwrap();
        let hmon_starting_point = Instant::now();

        assert!(monitor.inner.evaluate(hmon_starting_point));

        let _ = monitor.transition(StateTag::from("unknown"));

        assert!(!monitor.inner.evaluate(hmon_starting_point));
    }

    // TODO: enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__lg_invalid_trans, comp_req__health_monitor__lg_unknown_state, comp_req__health_monitor__detect_latency")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "requirements-analysis")]
    // #[record_property("Description", "Check that evaluate fails after an invalid transition.")]
    #[test]
    fn logic_monitor_evaluate_invalid_transition() {
        let allocator = ProtectedMemoryAllocator {};
        let monitor_tag = MonitorTag::from("logic_monitor");
        let state1 = StateTag::from("state1");
        let state2: StateTag = StateTag::from("state2");
        let state3 = StateTag::from("state3");
        let monitor = LogicMonitorBuilder::new(state1)
            .add_state(state1, &[state2])
            .add_state(state2, &[state3])
            .add_state(state3, &[])
            .build(monitor_tag, &allocator)
            .unwrap();
        let hmon_starting_point = Instant::now();

        assert!(monitor.inner.evaluate(hmon_starting_point));

        let _ = monitor.transition(state3);

        assert!(!monitor.inner.evaluate(hmon_starting_point));
    }
}
