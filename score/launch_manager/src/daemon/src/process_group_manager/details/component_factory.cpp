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

#include "score/mw/launch_manager/process_group_manager/details/component_factory.hpp"
#include "score/mw/launch_manager/common/log.hpp"
#include "score/mw/launch_manager/configuration/recovery_action_config.hpp"
#include "score/mw/launch_manager/process_group_manager/details/component.hpp"
#include "score/mw/launch_manager/process_group_manager/details/force_stop_action/empty_force_stop_action.hpp"
#include "score/mw/launch_manager/process_group_manager/details/force_stop_action/process_force_stop_action.hpp"
#include "score/mw/launch_manager/process_group_manager/details/local_recovery_action/restart_recovery_action.hpp"
#include "score/mw/launch_manager/process_group_manager/details/ready_condition/delay_ready_condition.hpp"
#include "score/mw/launch_manager/process_group_manager/details/ready_condition/empty_ready_condition.hpp"
#include "score/mw/launch_manager/process_group_manager/details/ready_condition/file_ready_condition.hpp"
#include "score/mw/launch_manager/process_group_manager/details/ready_condition/iready_condition.hpp"
#include "score/mw/launch_manager/process_group_manager/details/ready_condition/process_terminated_ready_condition.hpp"
#include "score/mw/launch_manager/process_group_manager/details/ready_condition/report_running_ready_condition.hpp"
#include "score/mw/launch_manager/process_group_manager/details/start_action/empty_start_action.hpp"
#include "score/mw/launch_manager/process_group_manager/details/start_action/process_start_action.hpp"
#include "score/mw/launch_manager/process_group_manager/details/stop_action/empty_stop_action.hpp"
#include "score/mw/launch_manager/process_group_manager/details/stop_action/process_stop_action.hpp"
#include "score/mw/launch_manager/process_group_manager/icomponent.hpp"
#include "score/mw/lifecycle/execution_error.h"
#include <score/assert.hpp>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>

namespace score::mw::lifecycle::internal
{

namespace
{

/// @brief Whether the ready condition can only be met by a process.
bool requiresProcess(const configuration::ReadyCondition& ready_condition) noexcept
{
    return std::holds_alternative<configuration::ProcessStarted>(ready_condition) ||
           std::holds_alternative<configuration::RunningReported>(ready_condition) ||
           std::holds_alternative<configuration::ProcessExited>(ready_condition);
}

/// @brief Create the ready condition for a component from its configuration.
/// @details Each configured ready condition maps to exactly one IReadyCondition.
/// @return The ready condition.
std::unique_ptr<const IReadyCondition> createReadyCondition(
    const configuration::ComponentConfig& config,
    osal::IProcess& launcher,
    const osal::IFileWaiter& file_waiter)
{
    return std::visit(
        [&launcher, &file_waiter](const auto& ready_condition) -> std::unique_ptr<const IReadyCondition> {
            using T = std::decay_t<decltype(ready_condition)>;
            if constexpr (std::is_same_v<T, std::monostate> || std::is_same_v<T, configuration::ProcessStarted>)
            {
                // Without a ready condition, the component is ready as soon as it is activated. A process is
                // ready as soon as it has been started.
                return std::make_unique<const EmptyReadyCondition>();
            }
            else if constexpr (std::is_same_v<T, configuration::RunningReported>)
            {
                return std::make_unique<const ReportRunningReadyCondition>(launcher);
            }
            else if constexpr (std::is_same_v<T, configuration::ProcessExited>)
            {
                return std::make_unique<const ProcessTerminatedReadyCondition>();
            }
            else if constexpr (std::is_same_v<T, configuration::Delay>)
            {
                return std::make_unique<const DelayReadyCondition>(ready_condition.delay);
            }
            else
            {
                static_assert(std::is_same_v<T, configuration::FileState>, "Unhandled ready condition type");
                // req-id: comp_req__launch_man__rc_file_state
                return std::make_unique<const FileReadyCondition>(
                    file_waiter, ready_condition.file_path, ready_condition.state, ready_condition.polling_interval);
            }
        },
        config.component_properties.ready_condition);
}

}  // namespace

ComponentFactory::ComponentFactory(
    osal::IProcess& launcher,
    SafeProcessMapInserter& process_map,
    const osal::IFileWaiter& file_waiter,
    ISupervisionFactory& supervision_factory)
    : launcher_(launcher),
      process_map_(process_map),
      file_waiter_(file_waiter),
      supervision_factory_(supervision_factory)
{
}

Result<std::unique_ptr<Component>> ComponentFactory::create(
    std::shared_ptr<configuration::ComponentConfig> config) const
{
    SCORE_LANGUAGE_FUTURECPP_ASSERT_MESSAGE(config != nullptr, "ComponentFactory requires a configuration");

    const bool has_process = std::holds_alternative<configuration::ProcessConfig>(config->process);
    if (!has_process && requiresProcess(config->component_properties.ready_condition))
    {
        LM_LOG_ERROR() << "Component" << config->name << "has no process, but its ready condition requires one";
        return MakeUnexpected(ExecErrc::kInvalidArguments);
    }

    std::unique_ptr<const IReadyCondition> ready_condition = createReadyCondition(*config, launcher_, file_waiter_);

    RecoveryAction recovery_action{};
    if (config->deployment_config.recovery_action.has_value() &&
        std::holds_alternative<configuration::RestartAction>(*config->deployment_config.recovery_action))
    {
        recovery_action = std::make_shared<const RestartRecoveryAction>();
    }

    if (!has_process)
    {
        // A component without a process has nothing to start or stop.
        return std::make_unique<Component>(
            std::make_unique<const EmptyStartAction>(),
            std::make_unique<const EmptyStopAction>(),
            std::make_unique<const EmptyForceStopAction>(),
            std::move(ready_condition),
            std::move(recovery_action),
            supervision_factory_,
            std::move(config));
    }

    // The actions refer to the configuration, which is kept alive by the component they belong to.
    auto start_action = std::make_unique<const ProcessStartAction>(launcher_, process_map_, *config);

    return std::make_unique<Component>(
        std::move(start_action),
        std::make_unique<const ProcessStopAction>(launcher_),
        std::make_unique<const ProcessForceStopAction>(launcher_),
        std::move(ready_condition),
        std::move(recovery_action),
        supervision_factory_,
        std::move(config));
}

}  // namespace score::mw::lifecycle::internal
