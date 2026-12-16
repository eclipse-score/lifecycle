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

#ifndef SCORE_LCM_ICOMPONENT_HPP_INCLUDED
#define SCORE_LCM_ICOMPONENT_HPP_INCLUDED

#include "score/mw/launch_manager/common/identifier_hash.hpp"
#include "score/mw/launch_manager/configuration/recovery_action_config.hpp"
#include "score/mw/launch_manager/process_group_manager/details/handle.hpp"
#include <score/stop_token.hpp>
#include <chrono>
#include <cstdint>
#include <optional>

namespace score::mw::lifecycle::internal
{

/// @brief A class that implements IComponent is a node in the configuration that can be activated or deactivated.
///
/// @details Each component type defines the implementation of how it shall reach the active and inactive states.
///          When a component becomes active, components that depend on it may be activated. When a component becomes
///          inactive, components it depends on may be deactivated.
///          For example, for a process implementation of IComponent, @c activate() could involve starting the process
///          and @c deactivate() could terminate the process.
class IComponent
{
  public:
    /// @brief Outcome of an activation or deactivation request.
    enum class [[nodiscard]] RequestResult : std::uint8_t
    {
        /// @brief The operation succeeded.
        kSuccess,

        /// @brief The operation timed out.
        kTimeout,

        /// @brief The operation failed.
        kFailure
    };

    /// @brief Effect of a reported process termination on the component.
    enum class [[nodiscard]] TerminationResult : std::uint8_t
    {
        /// @brief The termination does not affect the state of the component.
        kIgnore,

        /// @brief The component failed.
        kFailure
    };

    /// @brief Begin activation of the component.
    /// @p stop_token Token that can be stopped to exit the activation early.
    virtual RequestResult activate(score::cpp::stop_token stop_token) = 0;

    /// @brief Begin deactivation of the component.
    /// @p stop_token Token that can be stopped to exit the deactivation early.
    virtual RequestResult deactivate(score::cpp::stop_token stop_token) = 0;

    /// @brief Notify the component that the resource identified by @p terminated has terminated with status @p status.
    /// @details @p terminated only identifies the resource, it must not be used to interact with it (e.g. a
    ///          ProcessHandle carries no IPC sync object). A termination of a resource which the component no
    ///          longer tracks, e.g. a late termination of a previous instance, is ignored.
    virtual TerminationResult tryHandleTermination(const Handle& terminated, int32_t status) = 0;

    /// @brief Notify the component that its alive supervision has failed.
    /// @p failure_timestamp Timestamp that pinpoints the supervision failure.
    virtual void handleSupervisionFailure(std::chrono::nanoseconds /* failure_timestamp */)
    {
    }

    /// @brief Forcefully stop the resource of the component, if it has one and it is running.
    /// @details Does not wait for the termination. Components without a resource do nothing.
    /// @note This method is invoked from the main thread and must not block.
    virtual void forceStop()
    {
    }

    /// @returns The recovery action to execute after the component failed unexpectedly, or std::nullopt if none is
    ///          configured. Actions with scope configuration::RecoveryActionScope::kLocal are executed by
    ///          @c recover(), all others by the caller.
    [[nodiscard]] virtual const std::optional<configuration::RecoveryAction>& getRecoveryAction() const
    {
        static const std::optional<configuration::RecoveryAction> no_recovery_action{};
        return no_recovery_action;
    }

    /// @brief Execute the component-local recovery action after the component failed unexpectedly.
    /// @pre The component has been deactivated after the failure.
    /// @pre @c getRecoveryAction() returns an action with scope configuration::RecoveryActionScope::kLocal.
    /// @p stop_token Token that can be stopped to exit the recovery early.
    virtual RequestResult recover(score::cpp::stop_token /* stop_token */)
    {
        return RequestResult::kFailure;
    }

    /// @returns The identifier of the component in the graph.
    [[nodiscard]] virtual IdentifierHash getIdentifier() const = 0;

    /// @returns True if the component is active in the active Run Target.
    [[nodiscard]] virtual bool active() const = 0;

    virtual ~IComponent() = default;
};

}  // namespace score::mw::lifecycle::internal

#endif  // SCORE_LCM_ICOMPONENT_HPP_INCLUDED
