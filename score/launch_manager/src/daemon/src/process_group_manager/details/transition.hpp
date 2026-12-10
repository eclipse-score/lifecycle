/********************************************************************************
 * Copyright (c) 2026 Contributors to the Eclipse Foundation
 *
 * See the NOTICE file(s) distributed with this work for additional
 * information regarding copyright ownership.
 *
 * This program and the accompanying materials are made available under the
 * terms of the Apache License Version 2.0 which is available at
 * https://www.apache.org/licenses/LICENSE-2.0
 *
 * SPDX-License-Identifier: Apache-2.0
 ********************************************************************************/
#ifndef SCORE_LCM_TRANSITION_HPP
#define SCORE_LCM_TRANSITION_HPP

#include "score/mw/launch_manager/common/concurrency/fixed_size_queue.hpp"
#include "score/mw/launch_manager/common/constants.hpp"
#include "score/mw/launch_manager/process_group_manager/details/dependency_graph.hpp"

#include <score/assert.hpp>

#include <algorithm>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

namespace score::mw::lifecycle
{

/// @brief What should happen to a ready node right now.
enum class Action : std::uint8_t
{
    /// @brief deactivate the node
    Stop,

    /// @brief activate the node
    Start,
};

/// @brief Contains a node that is ready to be activated/deactivated
template <typename Key>
struct ReadyNode
{
    /// @brief Key of the graph node ready for processing.
    Key node;
    /// @brief Activation or deactivation to perform on the node.
    Action action;
};

template <typename T>
inline bool operator==(const ReadyNode<T>& lhs, const ReadyNode<T>& rhs)
{
    return lhs.node == rhs.node && lhs.action == rhs.action;
}
template <typename T>
inline bool operator!=(const ReadyNode<T>& lhs, const ReadyNode<T>& rhs)
{
    return !(lhs == rhs);
}

template <typename T, typename Key>
class TransitionBuilder;

/// @brief The Transition computes the nodes to activate/deactivate when
///        transitioning between states in the graph.
/// @details The Transition computes the nodes that need to be deactivated
///          (those nodes not reachable from the target state) and those that
///          need to be activated (those reachable from the target that are
///          not yet active).
///
template <typename Key, typename T>
class Transition
{
    // The transition is split into two phases:
    // - Stopping Phase: Every node that was running when the transition was set up (see NodeInfo::running_) and is
    //   not part of the target subgraph is deactivated. The stop set covers the whole graph rather than a source
    //   subgraph, so it also captures nodes left running by a previously aborted transition. Once all nodes in the
    //   Stopping phase are finished, the transition moves to the Starting phase.
    // - Starting Phase: The nodes of the target subgraph that were not running are activated. Once all nodes in the
    //   Starting phase are finished, the transition is complete.
    //
    // The transition does not read the component state while it is in flight. A node becomes ready when every
    // node it waits for in the current phase has been reported finished (see NodeInfo::waiting_for_).

    static_assert(
        std::is_trivially_copyable_v<Key>,
        "This class takes copies of keys so they should be trivially copyable");

    friend class TransitionBuilder<Key, T>;

  public:
    /// @brief Pop the next ready node, or std::nullopt if none is ready right now
    /// @details Unlike a getter, this CONSUMES: a node is returned at most once and
    /// is gone from the frontier the moment it's returned. Safe to interleave
    /// with onNodeFinished() — nodes onNodeFinished() appends are queued behind
    /// whatever's already pending, never lost, regardless of consumption order.
    std::optional<ReadyNode<Key>> nextReady()
    {
        if (state_.next_nodes.empty())
        {
            return std::nullopt;
        }
        return ReadyNode<Key>{state_.next_nodes.tryPop().value(), currentAction()};
    }

    /// @brief Input iterator that drains the transition via nextReady().
    /// @details Holds only a pointer + a cached ReadyNode — no allocation.
    /// CONSUMING: advancing pops from the shared frontier, so only one traversal (e.g. one range-for)
    /// should be in flight at a time; a second `begin()` continues where the
    /// first left off, it does not restart.
    class Iterator
    {
      public:
        using value_type = ReadyNode<Key>;
        using reference = ReadyNode<Key>;
        using difference_type = std::ptrdiff_t;
        using iterator_category = std::input_iterator_tag;
        using pointer = void;

        /// @brief Construct an end sentinel without an associated transition.
        Iterator() = default;
        /// @brief Construct an iterator and consume the first available ready node.
        /// @param owner Transition supplying ready nodes, or nullptr for an end sentinel.
        explicit Iterator(Transition* owner) : owner_(owner)
        {
            advance();
        }

        /// @brief Returns the current ready node.
        ReadyNode<Key> operator*() const
        {
            return *current_;
        }
        /// @brief Consumes the next ready node.
        Iterator& operator++()
        {
            advance();
            return *this;
        }
        /// @brief Equal if both iterators hold a ready node or both are exhausted.
        bool operator==(const Iterator& other) const
        {
            return current_.has_value() == other.current_.has_value();
        }
        /// @brief Negation of operator==().
        bool operator!=(const Iterator& other) const
        {
            return !(*this == other);
        }

      private:
        /// @brief Consume the next ready node, or clear the current value when none is available.
        void advance()
        {
            current_ = owner_ ? owner_->nextReady() : std::nullopt;
        }

        /// @brief Transition supplying ready nodes, or nullptr for the end sentinel.
        Transition* owner_ = nullptr;
        /// @brief Current ready node, or no value when iteration is exhausted.
        std::optional<ReadyNode<Key>> current_;
    };

    /// @brief Begin consuming ready nodes from the current frontier.
    Iterator begin()
    {
        return Iterator{this};
    }
    /// @brief Return the sentinel marking the end of the available ready nodes.
    Iterator end()
    {
        return Iterator{};
    }

    /// @brief Mark @p node finished and refresh the list of ready nodes
    /// @details A successor becomes ready when every node it waits for in the current phase has finished:
    ///   activation:   every dependency that is started in this transition
    ///   deactivation: every dependent that is stopped in this transition
    void onNodeFinished(Key node)
    {
        SCORE_LANGUAGE_FUTURECPP_ASSERT(isValidNode(node));

        --state_.pending;  // completion counter; only detects done-ness, never gates order

        if (state_.pending == 0)  // active phase drained
        {
            if (state_.phase == Phase::Stopping)
            {
                advanceToStarting();  // sets up the starting-phase heads
            }
            else
            {
                state_.phase = Phase::Done;
            }
            return;
        }

        // Still within the phase: the finished node no longer blocks its neighbours in the phase's
        // direction. A neighbour that waits for nothing else is appended behind whatever's already
        // waiting to be dispatched.
        const auto& successors = state_.phase == Phase::Starting ? graph_.dependents(node) : graph_.dependsOn(node);
        for (const Key s : successors)
        {
            if (!takesPartInPhase(s))
            {
                continue;
            }
            NodeInfo& info = state_.node_information.at(s);
            SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE(
                info.waiting_for_ > 0U, "A node would be queued twice in the same transition phase");
            if (info.waiting_for_ > 0U)
            {
                --info.waiting_for_;
                if (info.waiting_for_ == 0U)
                {
                    pushReady(s);
                }
            }
        }
    }

    /// @return True once every node participating in this transition has reached
    /// its terminal state.
    bool isFinished() const
    {
        return state_.phase == Phase::Done;
    }

    /// @return True iff @p node is needed by the target of this transition, i.e. it is the target itself or one of
    /// its transitive dependencies.
    /// @details Valid from the setup of this transition until the next one, also after this transition finished or
    /// was cancelled.
    bool isInTargetSubgraph(Key node) const
    {
        const auto it = state_.node_information.find(node);
        return (it != state_.node_information.end()) && it->second.in_target_subgraph_;
    }

  private:
    /// @brief True iff @p node is a node of the underlying graph.
    bool isValidNode(Key node) const
    {
        return graph_.find(node) != graph_.end();
    }

    /// @brief Construct a reusable Transition for the given graph.
    /// @details All the memory needed for a transition is allocated here, so that no further allocations are
    /// needed while the transition is in flight. The same transition object is then reused for multiple transitions by
    /// calling @ref setupTransition() with a new target node.
    explicit Transition(DependencyGraph<Key, T>& graph) : state_(graph.capacity()), graph_(graph)
    {
    }

    /// @brief Set up a fresh transition to @p target.
    /// @details Starts in the Stopping Phase: every node running and not needed by @p target is deactivated
    /// (taken from @p is_running across the whole graph, so nodes left running by a previous aborted transition are
    /// captured too). Then moves to the Starting Phase to bring up @p target.
    /// @param is_running Returns whether a node is running; called once per node, here.
    template <typename IsRunning>
    void setupTransition(Key target, const IsRunning& is_running)
    {
        // req-Id: comp_req__launch_man__dep_based_startup_order
        // Sets up or resets our stored info for this transition
        for (const auto& [key, value] : graph_)
        {
            // If the key is not present in the map, this will default construct into it
            NodeInfo& info = state_.node_information[key];
            info.in_target_subgraph_ = false;
            info.running_ = is_running(key);
            info.waiting_for_ = 0U;
        }

        state_.target_root = target;
        clearNextNodes();
        state_.pending = 0;
        state_.phase = Phase::Stopping;
        setupDeactivation(target);
        if (state_.pending == 0)
        {
            advanceToStarting();
        }
    }

    /// @brief Phase of the transition in progress.
    enum class Phase : std::uint8_t
    {
        /// @brief Deactivating nodes exclusive to the `source` state
        Stopping,

        /// @brief Activating new nodes that are exclusive to the `target` state
        Starting,

        /// @brief every participating node has reached its terminal state
        Done,
    };

    /// @brief Information about a graph node for the current transition.
    struct NodeInfo
    {
        /// @brief True if the node is in the subgraph of nodes we wish to process
        /// @details in_target_subgraph[i] is true iff node is reachable from target_root (i.e. belongs to the subgraph
        /// about to be running). Recomputed at every setup. Serves two purposes:
        ///   stopping:  the nodes excluded from the whole-graph stop scan, and the
        ///              nodes onNodeFinished must never (re)stop.
        ///   starting:  nodes that are directly or indirectly depended on by
        ///              the target_root.
        bool in_target_subgraph_{false};

        /// @brief True if the node was running when the transition was set up.
        /// @details Decides whether the node is stopped (running and not in the target subgraph) or started (not
        /// running and in the target subgraph) by this transition. It is not updated while the transition is in
        /// flight.
        bool running_{false};

        /// @brief Number of nodes this node still waits for in the current phase.
        /// @details Starting: its dependencies that are started in this transition and have not finished yet.
        /// Stopping: its dependents that are stopped in this transition and have not finished yet.
        /// The node becomes ready when this reaches 0.
        std::size_t waiting_for_{0U};
    };

    /// @brief Scheduling state of the current transition.
    struct State
    {
        /// @brief The destination subgraph's root (the `target` endpoint)
        Key target_root{};

        /// @brief The nodes that are ready to be activated/deactivated in the current phase, in the order they were
        /// discovered.
        internal::FixedSizeQueue<Key> next_nodes;
        /// @brief Number of nodes still to reach their terminal state in this phase.
        std::size_t pending = 0;
        /// @brief Current stopping, starting or completed phase of the transition.
        Phase phase = Phase::Done;

        /// @brief Information we need to maintain about graph nodes for the current transition
        std::unordered_map<Key, NodeInfo> node_information;

        /// @brief Initialize storage for transition scheduling and per-node information.
        /// @param nodes Number of graph nodes for which storage is reserved.
        explicit State(std::size_t nodes) : next_nodes(nodes)
        {
            node_information.reserve(nodes);
        }
    };

    /// @brief True if @p i is started by this transition: in the target subgraph and not running.
    bool isStartedByTransition(Key i) const
    {
        const NodeInfo& info = state_.node_information.at(i);
        return info.in_target_subgraph_ && !info.running_;
    }

    /// @brief True if @p i is stopped by this transition: running and not in the target subgraph.
    bool isStoppedByTransition(Key i) const
    {
        const NodeInfo& info = state_.node_information.at(i);
        return !info.in_target_subgraph_ && info.running_;
    }

    /// @brief True if @p i is started or stopped in the current phase.
    bool takesPartInPhase(Key i) const
    {
        return state_.phase == Phase::Starting ? isStartedByTransition(i) : isStoppedByTransition(i);
    }

    /// @brief Number of nodes in @p nodes that are started or stopped in the current phase.
    std::size_t countTakingPartInPhase(const std::vector<Key>& nodes) const
    {
        return static_cast<std::size_t>(std::count_if(nodes.begin(), nodes.end(), [this](Key i) {
            return takesPartInPhase(i);
        }));
    }

    /// @brief Add @p i to the nodes that are ready in the current phase.
    void pushReady(Key i)
    {
        const bool pushSuccessful = state_.next_nodes.push(i);
        SCORE_LANGUAGE_FUTURECPP_ASSERT_MESSAGE(pushSuccessful, "Transition queue should never exceed capacity");
    }

    /// @brief Progress and scheduling information for the current transition.
    State state_;
    /// @brief Graph supplying the dependency relationships.
    DependencyGraph<Key, T>& graph_;

    /// @brief The action based on whether the transition is in the Stopping or Starting phase
    Action currentAction() const
    {
        return state_.phase == Phase::Starting ? Action::Start : Action::Stop;
    }

    /// @brief Discard all queued ready nodes without changing the pending completion count.
    void clearNextNodes()
    {
        while (!state_.next_nodes.empty())
        {
            static_cast<void>(state_.next_nodes.tryPop());
        }
    }

    /// @brief Leave the Stopping phase for the Starting phase.
    /// @details Sets up activation of the `target` subgraph; if there is nothing to start (everything was
    /// already running), the transition is finished.
    void advanceToStarting()
    {
        state_.phase = Phase::Starting;
        state_.pending = 0;
        clearNextNodes();

        setupActivation(state_.target_root);
        if (state_.pending == 0)
        {
            state_.phase = Phase::Done;
        }
    }

    /// @brief Setup the starting phase of the transition
    /// @details This will traverse the target subgraph and initialize the following bookkeeping structures:
    /// - waiting_for: the number of dependencies each started node waits for
    /// - next_nodes: the list of nodes that are ready to be activated (those that wait for no dependency)
    /// - pending: the count of nodes that are still to be activated
    void setupActivation(Key root)
    {
        graph_.traverse(root, [this](Key i) -> const std::vector<Key>& {
            if (isStartedByTransition(i))
            {
                ++state_.pending;
                NodeInfo& info = state_.node_information.at(i);
                info.waiting_for_ = countTakingPartInPhase(graph_.dependsOn(i));
                if (info.waiting_for_ == 0U)
                {
                    pushReady(i);
                }
            }
            return graph_.dependsOn(i);
        });
    }

    /// @brief Setup the Stopping phase of the transition
    /// @details First traverses the target subgraph to initialize:
    /// - in_target_subgraph: marks the nodes that are part of the target subgraph (must stay running)
    /// Then scans the complete graph to initialize:
    /// - pending: the count of running nodes that must be deactivated
    /// - waiting_for: the number of dependents each stopped node waits for
    /// - next_nodes: those already ready to be deactivated (they wait for no dependent)
    /// The stop set is every node that is running (see NodeInfo::running_) and is not in the target subgraph.
    /// Deriving it from the component state rather than from a source root makes it independent of how the previous
    /// transition ended, so nodes left running by an aborted transition — even ones outside any assumed source
    /// subgraph — are still stopped.
    void setupDeactivation(Key target)
    {
        graph_.traverse(target, [this](Key i) -> const std::vector<Key>& {
            state_.node_information[i].in_target_subgraph_ = true;
            return graph_.dependsOn(i);
        });

        for (auto& [key, info] : state_.node_information)
        {
            if (isStoppedByTransition(key))
            {
                ++state_.pending;
                info.waiting_for_ = countTakingPartInPhase(graph_.dependents(key));
                if (info.waiting_for_ == 0U)
                {
                    pushReady(key);
                }
            }
        }
    }
};

/// @brief The TransitionBuilder owns the single Transition object for a given graph, which is reused for each
/// Transition.
/// @details The builder only supports a single transition at a time. It is
/// expected that whenever a new transition is created, the previous one is no longer in use.
/// The reason is that Memory is only allocated during initialization and then reused for each transition.
template <typename Key, typename T>
class TransitionBuilder final
{
  public:
    /// @brief Initialize the reusable transition for the supplied dependency graph.
    /// @param graph Graph supplying components and their dependency relationships.
    explicit TransitionBuilder(DependencyGraph<Key, T>& graph) : transition_(graph)
    {
    }

    /// @brief A transition to @p target
    /// @details First deactivates every node running that is not needed by @p target (keeping anything shared with
    /// @p target active), then activates all nodes reachable from @p target that are not running. The stop set is
    /// derived from the component state, so this recovers correctly even when a previous transition was aborted
    /// mid-flight.
    /// @param target Root node of the subgraph that must be running at the end of the transition.
    /// @param is_running Callable `bool(Key)` that returns whether a node is running. It is called once per node
    /// when the transition is set up.
    template <typename IsRunning>
    Transition<Key, T>& createTransition(Key target, const IsRunning& is_running)
    {
        SCORE_LANGUAGE_FUTURECPP_ASSERT(transition_.isValidNode(target));
        transition_.setupTransition(target, is_running);
        return transition_;
    }

  private:
    /// @brief The single reusable transition
    Transition<Key, T> transition_;
};

}  // namespace score::mw::lifecycle

#endif  // SCORE_LCM_TRANSITION_HPP
