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

enum class ApplicationType : std::uint8_t
{
    Native = 0,
    Reporting = 1,
    ReportingAndSupervised = 2,
    StateManager = 3
};

struct ApplicationProfile
{
    ApplicationType application_type{ApplicationType::Native};
    bool is_self_terminating{};
    std::optional<ComponentAliveSupervision> alive_supervision;
};

enum class FileExistenceState : uint8_t
{
    Exists = 0,
    NotExisting,
};

struct FileState
{
    std::string file_path;
    FileExistenceState state;
    std::chrono::milliseconds polling_interval;
};

struct Delay
{
    std::chrono::milliseconds delay;
};

enum class ProcessState : std::uint8_t
{
    Running = 0,
    Terminated = 1
};

using ReadyCondition = std::variant<ProcessState, FileState, Delay>;

struct ResourceLimit
{
    int resource;
    struct ::rlimit limit;
};

struct ComponentProperties
{
    ApplicationProfile application_profile{};
    std::vector<std::string> depends_on;
    ReadyCondition ready_condition;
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
    // req-Id: comp_req__launch_man__terminal_support
    /// @brief Absolute path of the file that becomes stdin, stdout and stderr of the component. If set, the component
    /// is started as a session leader, and a terminal becomes the controlling terminal of the new session.
    std::optional<std::string> terminal;
};
struct DeploymentConfig
{
    uint32_t ready_timeout_ms{};
    uint32_t shutdown_timeout_ms{};
    Environment environmental_variables;
    ProcessCommand process_command;
    std::string working_dir;
    // Total number of activation attempts, including the first one. At least 1.
    std::uint8_t activation_attempts{1U};
    // Currently not evaluated by the Launch Manager
    std::uint32_t activation_retry_delay_ms{};
    std::optional<RecoveryAction> recovery_action;
    Sandbox sandbox{};
};

struct ComponentConfig
{
    std::string name;
    ComponentProperties component_properties{};
    DeploymentConfig deployment_config{};
};

}  // namespace score::mw::lifecycle::internal::configuration

#endif  // COMPONENT_CONFIG_HPP
