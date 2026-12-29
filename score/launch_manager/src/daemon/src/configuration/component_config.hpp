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
#ifndef COMPONENT_CONFIG_HPP
#define COMPONENT_CONFIG_HPP

#include <sys/resource.h>
#include <sys/types.h>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "score/mw/launch_manager/configuration/environment_config.hpp"
#include "score/mw/launch_manager/configuration/process_command.hpp"
#include "score/mw/launch_manager/configuration/recovery_action_config.hpp"

namespace score::mw::lifecycle::internal::configuration
{

struct ComponentAliveSupervision
{
    std::uint32_t reporting_cycle_ms{};
    std::uint32_t failed_cycles_tolerance{};
    std::optional<std::uint32_t> min_indications;
    std::optional<std::uint32_t> max_indications;
};

enum class FileExistenceState : uint8_t
{
    Exists = 0,
    NotExisting,
};

/// @brief Ready once the file has reached the required state.
struct FileState
{
    std::string file_path;
    FileExistenceState state;
    std::chrono::milliseconds polling_interval;
    /// @brief Whether an exit with status 0 after the component became Ready is not a failure.
    bool clean_exit_allowed{false};
};

/// @brief Ready once a fixed delay has expired after the process was started, or after the component was
///        activated for a component without a process.
struct Delay
{
    std::chrono::milliseconds delay;
    /// @brief Whether an exit with status 0 after the component became Ready is not a failure.
    bool clean_exit_allowed{false};
};

/// @brief Ready once the process was spawned successfully.
struct ProcessStarted
{
    /// @brief Whether an exit with status 0 after the component became Ready is not a failure.
    bool clean_exit_allowed{false};
};

/// @brief Ready once the process reports kRunning via the lifecycle API.
struct RunningReported
{
    /// @brief Whether an exit with status 0 after the component became Ready is not a failure.
    bool clean_exit_allowed{false};
};

/// @brief Ready once the process exits with status 0. A termination of the process is only expected with this ready
///        condition, or after Ready with clean_exit_allowed.
struct ProcessExited
{
};

/// @brief Decides when a component is Ready. Exactly one ready condition, never a sequence of them.
/// @details std::monostate means no ready condition: the component is Ready as soon as it is activated, i.e. as soon
///          as its dependencies are Ready. Only valid for a component without a process.
using ReadyCondition = std::variant<std::monostate, ProcessStarted, RunningReported, ProcessExited, FileState, Delay>;

/// @brief Whether the ready condition allows the process to exit with status 0 after the component became Ready.
/// @details Only process_started, running_reported, file_state and delay can allow it. With process_exited the exit is
///          the ready condition itself.
inline bool isCleanExitAllowed(const ReadyCondition& ready_condition) noexcept
{
    if (const auto* const process_started = std::get_if<ProcessStarted>(&ready_condition))
    {
        return process_started->clean_exit_allowed;
    }
    if (const auto* const running_reported = std::get_if<RunningReported>(&ready_condition))
    {
        return running_reported->clean_exit_allowed;
    }
    if (const auto* const file_state = std::get_if<FileState>(&ready_condition))
    {
        return file_state->clean_exit_allowed;
    }
    if (const auto* const delay = std::get_if<Delay>(&ready_condition))
    {
        return delay->clean_exit_allowed;
    }
    return false;
}

/// @brief Marks a component which needs special treatment from the Launch Manager.
enum class Role : std::uint8_t
{
    StateManager = 0
};

struct ResourceLimit
{
    int resource;
    struct ::rlimit limit;
};

struct Sandbox
{
    uid_t uid{};
    gid_t gid{};
    std::vector<gid_t> supplementary_group_ids;
    std::optional<std::string> security_policy;
    std::int32_t scheduling_policy;
    std::int32_t scheduling_priority{};
    std::vector<ResourceLimit> rlimits;
    std::optional<std::uint64_t> affinity_mask;
    std::optional<mode_t> umask;
};

/// @brief Settings that apply to every kind of component, from the component_properties section.
struct ComponentProperties
{
    std::vector<std::string> depends_on;
    ReadyCondition ready_condition;
    std::optional<Role> role;
};

/// @brief Settings that apply to every kind of component, from the deployment_config section.
struct DeploymentConfig
{
    uint32_t ready_timeout_ms{};
    // Total number of activation attempts, including the first one. At least 1.
    std::uint8_t activation_attempts{1U};
    // Currently not evaluated by the Launch Manager
    std::uint32_t activation_retry_delay_ms{};
    std::optional<RecoveryAction> recovery_action;
};

/// @brief Settings that only apply to a component which runs a process, from both configuration sections.
struct ProcessConfig
{
    ProcessCommand process_command;
    std::string working_dir;
    Environment environmental_variables;
    Sandbox sandbox{};
    uint32_t shutdown_timeout_ms{};
    /// @brief Alive supervision parameters, or std::nullopt if the process is not supervised.
    std::optional<ComponentAliveSupervision> alive_supervision;
};

struct ComponentConfig
{
    std::string name;
    ComponentProperties component_properties{};
    DeploymentConfig deployment_config{};
    /// @brief What the component runs: nothing (std::monostate) or a process.
    std::variant<std::monostate, ProcessConfig> process;
};

}  // namespace score::mw::lifecycle::internal::configuration

#endif  // COMPONENT_CONFIG_HPP
