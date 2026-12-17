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
#ifndef SCORE_LCM_DEPENDENCY_GRAPH_HPP
#define SCORE_LCM_DEPENDENCY_GRAPH_HPP

#include "score/assert.hpp"
#include "score/mw/launch_manager/common/concurrency/fixed_size_queue.hpp"

#include <algorithm>
#include <cstddef>
#include <unordered_map>
#include <vector>

namespace score::mw::lifecycle
{

/// @brief Stores a set of nodes as a directed acyclic graph (DAG) with edges representing dependencies between nodes.
/// @details The class provides methods to create and traverse the graph.
template <class Key, class T>
class DependencyGraph
{
  private:
    static_assert(
        std::is_trivially_copyable_v<Key>,
        "This class takes copies of keys so they should be trivially copyable");

    /// @brief Wrapper around objects in the graph to store information about dependencies.
    struct GraphNode
    {
        /// @brief The underlying object stored in this graph.
        T value;
        /// @brief Nodes that this node needs to be ready before it can launch.
        std::vector<Key> depends_on;
        /// @brief Nodes that depend on this node being ready before they can launch.
        std::vector<Key> dependents;

        /// @brief Temporary flag set when this node is traversed.
        /// @warning This should be reset at the start of each traversal for valid results.
        bool visited{false};

        /// @brief Constructor to allow in-place construction of T.
        template <typename... Args>
        explicit GraphNode(Args&&... args) : value(std::forward<Args>(args)...)
        {
        }
    };

    using iterator = typename std::unordered_map<Key, GraphNode>::iterator;

  public:
    /// @param count The exact number of nodes that will be added.
    ///
    /// @details The size of the internal traversal queue is either count - 1 or 1. This is because in each traversal
    /// one node is pushed to the queue and then popped. From then on, dependencies are pushed to the queue.
    explicit DependencyGraph(const std::size_t count) : capacity_(count), traversal_queue_(std::max(count, 2UL) - 1)
    {
        nodes_.reserve(count);
    }

    /// @brief Construct a new node in-place. Returns the node's key.
    /// @warning If the key is already present in the graph, the new node is not inserted.
    template <typename... Args>
    Key try_emplace(Key key, Args&&... args)
    {
        std::pair<iterator, bool> res = nodes_.try_emplace(key, std::forward<Args>(args)...);
        SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE(
            res.second, "Element was not inserted. This means that the key was already present in the map.");
        return res.first->first;
    }

    /// @brief Add an edge: @p node depends on @p depends_on.
    /// During activation, depends_on will be started before node.
    /// During deactivation, node will be stopped before depends_on.
    /// @pre @p node and @p depends_on must both be present in the graph
    void addDependency(Key node, Key depends_on)
    {
        SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE(
            nodes_.at(node).depends_on.size() < capacity(),
            "More dependencies added than there are nodes in the graph");
        SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE(
            nodes_.at(depends_on).dependents.size() < capacity(),
            "More dependencies added than there are nodes in the graph");
        nodes_.at(node).depends_on.push_back(depends_on);
        nodes_.at(depends_on).dependents.push_back(node);
    }

    /// @return The number of nodes in the graph.
    std::size_t size() const noexcept
    {
        return nodes_.size();
    }

    /// @return The number of nodes this graph can hold without reallocating (the @c count
    /// reserved at construction).
    std::size_t capacity() const noexcept
    {
        return capacity_;
    }

    /// @brief Returns a mutable reference to the node at @p key
    /// @pre @p key must be present in the graph.
    T& operator[](Key key)
    {
        return nodes_.at(key).value;
    }

    /// @brief Returns a constant reference to the node at @p key
    /// @pre @p key must be present in the graph.
    const T& operator[](const Key key) const
    {
        return nodes_.at(key).value;
    }

    /// @return The nodes that @p key depends on.
    /// @pre @p key must be present in the graph.
    const std::vector<Key>& dependsOn(Key key) const
    {
        return nodes_.at(key).depends_on;
    }

    /// @return The nodes that depend on @p key.
    /// @pre @p key must be present in the graph.
    const std::vector<Key>& dependents(Key key) const
    {
        return nodes_.at(key).dependents;
    }

    /// @brief Traverse the graph, starting at @p start, performing @p per_node
    ///        on each node and moving to the nodes provided by the return
    ///        value from @p per_node.
    /// @pre @p start must be present in the graph.
    template <typename PerNodeFn>
    void traverse(Key start, PerNodeFn per_node)
    {
        std::for_each(nodes_.begin(), nodes_.end(), [](std::pair<const Key, GraphNode>& it) {
            GraphNode& node = it.second;
            node.visited = false;
        });
        auto push_res = traversal_queue_.push(start);
        static_cast<void>(push_res);
        SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE(push_res, "Traversal queue was already full");
        nodes_.at(start).visited = true;
        while (!traversal_queue_.empty())
        {
            const auto pop_res = traversal_queue_.tryPop();
            SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE(
                pop_res.has_value(), "Pop failed even though queue was not empty");
            const auto current = pop_res.value();

            const auto& neighbors = per_node(current);

            for (const auto neighbor : neighbors)
            {
                if (nodes_.at(neighbor).visited)
                {
                    continue;
                }
                push_res = traversal_queue_.push(neighbor);
                SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE(push_res, "Traversal queue was already full");
                nodes_.at(neighbor).visited = true;
            }
        }
    }

    /// @brief Iterator over node values.
    struct ValueIterator
    {
        /// @brief Underlying map iterator used to access the key and stored node value.
        iterator it;
        /// @brief Returns the key and a reference to the stored node value.
        std::pair<Key, T&> operator*()
        {
            return std::pair<Key, T&>(it->first, it->second.value);
        }

        /// @brief Moves to the next node.
        ValueIterator& operator++()
        {
            ++it;
            return *this;
        }

        /// @brief True if the underlying map iterators differ.
        bool operator!=(const ValueIterator& other) const
        {
            return it != other.it;
        }

        /// @brief True if the underlying map iterators are equal.
        bool operator==(const ValueIterator& other) const
        {
            return it == other.it;
        }
    };

    /// @returns Iterator at the beginning of the nodes store.
    ValueIterator begin()
    {
        return ValueIterator{nodes_.begin()};
    }

    /// @returns Iterator at the end of the nodes store.
    ValueIterator end()
    {
        return ValueIterator{nodes_.end()};
    }

    /// @brief Find the node associated with the given key.
    /// @param key Identifier of the node to find.
    /// @returns Iterator to the node, or end() if the key is absent.
    ValueIterator find(Key key)
    {
        return ValueIterator{nodes_.find(key)};
    }

  private:
    /// @brief The number of nodes the graph expects to hold
    std::size_t capacity_;

    /// @brief Nodes indexed by key, including their dependency relationships.
    std::unordered_map<Key, GraphNode> nodes_;

    /// @brief Presized queue reused by single-threaded traversals.
    internal::FixedSizeQueue<Key> traversal_queue_;
};

}  // namespace score::mw::lifecycle

#endif  // SCORE_LCM_DEPENDENCY_GRAPH_HPP
