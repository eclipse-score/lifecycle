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

#include "score/launch_manager/src/daemon/src/configuration/details/flatbuffer_type_converters.hpp"

#include <sched.h>
#include <score/assert.hpp>
#include <sys/resource.h>
#include <sys/types.h>
#include <chrono>
#include <cstdint>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "flatbuffers/stl_emulation.h"
#include "score/launch_manager/src/daemon/src/configuration/details/lm_flatcfg_generated.h"
#include "score/mw/launch_manager/common/log.hpp"
#include "score/mw/launch_manager/configuration/process_command.hpp"

namespace score::mw::lifecycle::internal::configuration
{

namespace
{

template <typename T>
score::cpp::expected<T, IConfigLoader::Error> requireScalarValue(
    const ::flatbuffers::Optional<T>& field,
    const std::string_view field_name)
{
    if (!field.has_value())
    {
        LM_LOG_ERROR() << field_name << "is required but missing";
        return score::cpp::make_unexpected(IConfigLoader::Error::InvalidFormat);
    }
    return *field;
}

/// @brief Reads a required scalar field and checks that it fits into TargetT.
template <typename TargetT, typename FieldT>
score::cpp::expected<TargetT, IConfigLoader::Error> requireScalarInRange(
    const ::flatbuffers::Optional<FieldT>& field,
    const std::string_view field_name)
{
    const auto value = requireScalarValue(field, field_name);
    if (!value.has_value())
    {
        return score::cpp::make_unexpected(value.error());
    }
    return validateRange<TargetT>(*value, field_name);
}

/// @brief Clamps @p priority to the range the OS supports for @p policy, logging a warning if it is changed.
/// @details Done once at load time, so all process start implementations apply the same priority. The range of
///          each policy is only read from the OS the first time the policy is encountered.
std::int32_t clampSchedulingPriority(
    const std::int32_t policy,
    const std::int32_t priority,
    SchedulingPriorityRanges& priority_ranges)
{
    auto range = priority_ranges.find(policy);
    if (range == priority_ranges.end())
    {
        const SchedulingPriorityRange os_range{sched_get_priority_min(policy), sched_get_priority_max(policy)};
        range = priority_ranges.emplace(policy, os_range).first;
    }
    const std::int32_t min_priority = range->second.min;
    const std::int32_t max_priority = range->second.max;
    if (priority < min_priority)
    {
        LM_LOG_WARN() << "Scheduling priority" << priority << "is below minimum" << min_priority << "for policy"
                      << policy << ", setting to minimum";
        return min_priority;
    }
    if (priority > max_priority)
    {
        LM_LOG_WARN() << "Scheduling priority" << priority << "is above maximum" << max_priority << "for policy"
                      << policy << ", setting to maximum";
        return max_priority;
    }
    return priority;
}

template <typename T>
std::optional<T> optionalScalarValue(const ::flatbuffers::Optional<T>& field)
{
    return field.has_value() ? std::optional<T>{*field} : std::nullopt;
}

// Special constant representing "unlimited" for rlimit bounds.
constexpr std::uint64_t kRlimitUnlimitedSentinel{0xFFFFFFFFFFFFFFFFULL};

rlim_t resolveRlimitBound(const std::uint64_t bound) noexcept
{
    return bound == kRlimitUnlimitedSentinel ? RLIM_INFINITY : static_cast<rlim_t>(bound);
}

}  // anonymous namespace

Role convertRole(fb::Role fb_role)
{
    switch (fb_role)
    {
        case fb::Role::StateManager:
            return Role::StateManager;
    }
    SCORE_LANGUAGE_FUTURECPP_UNREACHABLE_MESSAGE("Unknown Role enum value");
}

FileExistenceState convertFileExistenceState(fb::FileExistenceState fb_state)
{
    switch (fb_state)
    {
        case fb::FileExistenceState::NotExisting:
            return FileExistenceState::NotExisting;
        case fb::FileExistenceState::Exists:
            return FileExistenceState::Exists;
    }
    SCORE_LANGUAGE_FUTURECPP_UNREACHABLE();
}

score::cpp::expected<int32_t, IConfigLoader::Error> convertSchedulingPolicy(fb::SchedulingPolicy policy)
{
    switch (policy)
    {
        case fb::SchedulingPolicy::OTHER:
            return SCHED_OTHER;
        case fb::SchedulingPolicy::FIFO:
            return SCHED_FIFO;
        case fb::SchedulingPolicy::RR:
            return SCHED_RR;
        default:
            LM_LOG_ERROR() << "Unsupported scheduling policy:" << static_cast<int>(policy);
            return score::cpp::make_unexpected(IConfigLoader::Error::InvalidFormat);
    }
}

score::cpp::expected<int32_t, IConfigLoader::Error> requireSchedulingPolicy(
    const ::flatbuffers::Optional<fb::SchedulingPolicy>& field,
    const std::string_view field_name)
{
    const auto policy = requireScalarValue(field, field_name);
    if (!policy.has_value())
    {
        return score::cpp::make_unexpected(policy.error());
    }
    return convertSchedulingPolicy(*policy);
}

int toPlatformResource(fb::RlimitResource fb_resource)
{
    switch (fb_resource)
    {
        case fb::RlimitResource::POSIX_RLIMIT_AS:
            return RLIMIT_AS;
        case fb::RlimitResource::POSIX_RLIMIT_CORE:
            return RLIMIT_CORE;
        case fb::RlimitResource::POSIX_RLIMIT_CPU:
            return RLIMIT_CPU;
        case fb::RlimitResource::POSIX_RLIMIT_DATA:
            return RLIMIT_DATA;
        case fb::RlimitResource::POSIX_RLIMIT_FSIZE:
            return RLIMIT_FSIZE;
        case fb::RlimitResource::POSIX_RLIMIT_NOFILE:
            return RLIMIT_NOFILE;
        case fb::RlimitResource::POSIX_RLIMIT_STACK:
            return RLIMIT_STACK;
    }
    SCORE_LANGUAGE_FUTURECPP_UNREACHABLE_MESSAGE("Got an unknown rlimit resource selector");
}

score::cpp::expected<std::vector<ResourceLimit>, IConfigLoader::Error> convertRlimits(
    const ::flatbuffers::Vector<::flatbuffers::Offset<fb::Rlimit>>* vec)
{
    std::vector<ResourceLimit> result;
    if (vec != nullptr)
    {
        result.reserve(vec->size());
        for (const auto* rl : *vec)
        {
            if (rl != nullptr)
            {
                const auto resource = requireScalarValue(rl->resource(), "RLimit::resource");
                if (!resource.has_value())
                {
                    return score::cpp::make_unexpected(resource.error());
                }
                const auto soft_limit = requireScalarValue(rl->soft(), "RLimit::soft");
                if (!soft_limit.has_value())
                {
                    return score::cpp::make_unexpected(soft_limit.error());
                }
                const auto hard_limit = requireScalarValue(rl->hard(), "RLimit::hard");
                if (!hard_limit.has_value())
                {
                    return score::cpp::make_unexpected(hard_limit.error());
                }

                const int platform_resource = toPlatformResource(*resource);
                const struct ::rlimit limit{resolveRlimitBound(*soft_limit), resolveRlimitBound(*hard_limit)};
                result.push_back(ResourceLimit{platform_resource, limit});
            }
        }
    }
    return result;
}

std::string safeString(const ::flatbuffers::String* s)
{
    return s ? s->str() : std::string{};
}

std::vector<std::string> convertStringVector(
    const ::flatbuffers::Vector<::flatbuffers::Offset<::flatbuffers::String>>* vec)
{
    std::vector<std::string> result;
    if (vec != nullptr)
    {
        result.reserve(vec->size());
        for (const auto* s : *vec)
        {
            result.emplace_back(s ? s->str() : std::string{});
        }
    }
    return result;
}

score::cpp::expected<std::vector<gid_t>, IConfigLoader::Error> convertGidVector(
    const ::flatbuffers::Vector<int64_t>* vec)
{
    std::vector<gid_t> result;
    if (vec != nullptr)
    {
        result.reserve(vec->size());
        for (const auto val : *vec)
        {
            auto gid = validateRange<gid_t>(val, "Sandbox supplementary group id");
            if (!gid.has_value())
            {
                return score::cpp::make_unexpected(gid.error());
            }
            result.emplace_back(*gid);
        }
    }
    return result;
}

Environment convertEnvironmentalVariables(
    const ::flatbuffers::Vector<::flatbuffers::Offset<fb::EnvironmentalVariable>>* vec)
{
    Environment result;
    if (vec != nullptr)
    {
        std::vector<EnvironmentVariable> entries;
        entries.reserve(vec->size());
        for (const auto* ev : *vec)
        {
            if (ev != nullptr)
            {
                SCORE_LANGUAGE_FUTURECPP_ASSERT_PRD_MESSAGE(
                    ev->key(), "EnvironmentalVariable::key must never be nullptr as it is required in the schema");
                SCORE_LANGUAGE_FUTURECPP_ASSERT_PRD_MESSAGE(
                    ev->value(), "EnvironmentalVariable::value must never be nullptr as it is required in the schema");
                entries.emplace_back(ev->key()->str(), ev->value()->str());
            }
        }
        result.set(std::move(entries));
    }
    return result;
}

std::optional<SwitchRunTargetAction> convertSwitchRunTargetAction(const fb::SwitchRunTargetAction* sa)
{
    if (sa == nullptr)
    {
        return std::nullopt;
    }
    SCORE_LANGUAGE_FUTURECPP_ASSERT_PRD_MESSAGE(
        sa->run_target(), "SwitchRunTargetAction::run_target must never be nullptr as it is required in the schema");
    return SwitchRunTargetAction{sa->run_target()->str()};
}

SwitchRunTargetAction convertRequiredSwitchRunTargetAction(const fb::SwitchRunTargetAction* sa)
{
    SCORE_LANGUAGE_FUTURECPP_ASSERT_PRD_MESSAGE(
        sa, "SwitchRunTargetAction must never be nullptr as it is required in the schema");
    return convertSwitchRunTargetAction(sa).value();
}

score::cpp::expected<std::optional<RecoveryAction>, IConfigLoader::Error> convertRecoveryAction(
    const fb::RecoveryAction* ra)
{
    if (ra == nullptr)
    {
        return std::optional<RecoveryAction>{};
    }
    const bool has_switch = ra->switch_run_target() != nullptr;
    const bool has_restart = ra->restart() != nullptr;
    if (has_switch == has_restart)
    {
        LM_LOG_ERROR() << "RecoveryAction must have exactly one of switch_run_target or restart set";
        return score::cpp::make_unexpected(IConfigLoader::Error::InvalidFormat);
    }
    if (has_switch)
    {
        return std::optional<RecoveryAction>{convertRequiredSwitchRunTargetAction(ra->switch_run_target())};
    }
    return std::optional<RecoveryAction>{RestartAction{}};
}

score::cpp::expected<ComponentAliveSupervision, IConfigLoader::Error> convertComponentAliveSupervision(
    const fb::ComponentAliveSupervision* fb_cas)
{
    ComponentAliveSupervision result{};
    if (fb_cas != nullptr)
    {
        auto reporting_cycle =
            requireScalarValue(fb_cas->reporting_cycle_ms(), "ComponentAliveSupervision::reporting_cycle_ms");
        if (!reporting_cycle.has_value())
        {
            return score::cpp::make_unexpected(reporting_cycle.error());
        }
        auto failed_cycles_tolerance =
            requireScalarValue(fb_cas->failed_cycles_tolerance(), "ComponentAliveSupervision::failed_cycles_tolerance");
        if (!failed_cycles_tolerance.has_value())
        {
            return score::cpp::make_unexpected(failed_cycles_tolerance.error());
        }
        result.reporting_cycle_ms = *reporting_cycle;
        result.failed_cycles_tolerance = *failed_cycles_tolerance;
        result.min_indications = optionalScalarValue(fb_cas->min_indications());
        result.max_indications = optionalScalarValue(fb_cas->max_indications());

        if (!result.min_indications.has_value() && !result.max_indications.has_value())
        {
            LM_LOG_ERROR()
                << "ComponentAliveSupervision requires at least one of min_indications or max_indications to be set";
            return score::cpp::make_unexpected(IConfigLoader::Error::InvalidFormat);
        }
    }
    return result;
}

score::cpp::expected<FileState, IConfigLoader::Error> convertFileState(const fb::FileState& fb_fs)
{
    SCORE_LANGUAGE_FUTURECPP_ASSERT_PRD_MESSAGE(
        fb_fs.file_path(), "FileState::file_path must never be nullptr as it is required in the schema");

    auto polling_interval_ms = requireScalarValue(fb_fs.polling_interval_ms(), "FileState::polling_interval_ms");
    if (!polling_interval_ms.has_value())
    {
        return score::cpp::make_unexpected(polling_interval_ms.error());
    }
    return FileState{
        fb_fs.file_path()->str(),
        convertFileExistenceState(fb_fs.state()),
        std::chrono::milliseconds{*polling_interval_ms},
        fb_fs.clean_exit_allowed()};
}

score::cpp::expected<ReadyCondition, IConfigLoader::Error> convertReadyCondition(const fb::ReadyCondition* fb_rc)
{
    SCORE_LANGUAGE_FUTURECPP_ASSERT_PRD_MESSAGE(fb_rc != nullptr, "ReadyCondition must not be nullptr");

    const int configured =
        static_cast<int>(fb_rc->process_started() != nullptr) + static_cast<int>(fb_rc->running_reported() != nullptr) +
        static_cast<int>(fb_rc->process_exited() != nullptr) + static_cast<int>(fb_rc->file_state() != nullptr) +
        static_cast<int>(fb_rc->delay() != nullptr);
    if (configured != 1)
    {
        LM_LOG_ERROR() << "ReadyCondition must have exactly one of process_started, running_reported, "
                          "process_exited, file_state and delay set";
        return score::cpp::make_unexpected(IConfigLoader::Error::InvalidFormat);
    }

    if (fb_rc->process_started() != nullptr)
    {
        return ReadyCondition{ProcessStarted{fb_rc->process_started()->clean_exit_allowed()}};
    }
    if (fb_rc->running_reported() != nullptr)
    {
        return ReadyCondition{RunningReported{fb_rc->running_reported()->clean_exit_allowed()}};
    }
    if (fb_rc->process_exited() != nullptr)
    {
        return ReadyCondition{ProcessExited{}};
    }
    if (fb_rc->file_state() != nullptr)
    {
        auto file_state = convertFileState(*(fb_rc->file_state()));
        if (!file_state.has_value())
        {
            LM_LOG_ERROR() << "Invalid value for ReadyCondition::file_state";
            return score::cpp::make_unexpected(file_state.error());
        }
        return ReadyCondition{*file_state};
    }

    auto delay_ms = requireScalarValue(fb_rc->delay()->delay_ms(), "Delay::delay_ms");
    if (!delay_ms.has_value())
    {
        return score::cpp::make_unexpected(delay_ms.error());
    }
    if (*delay_ms == 0U)
    {
        LM_LOG_ERROR() << "Delay::delay_ms must be greater than 0";
        return score::cpp::make_unexpected(IConfigLoader::Error::InvalidFormat);
    }
    return ReadyCondition{Delay{std::chrono::milliseconds{*delay_ms}, fb_rc->delay()->clean_exit_allowed()}};
}

score::cpp::expected<ComponentProperties, IConfigLoader::Error> convertComponentProperties(
    const fb::ComponentProperties* fb_cp)
{
    ComponentProperties result{};
    if (fb_cp != nullptr)
    {
        result.depends_on = convertStringVector(fb_cp->depends_on());
        if (fb_cp->ready_condition() != nullptr)
        {
            auto ready_condition = convertReadyCondition(fb_cp->ready_condition());
            if (!ready_condition.has_value())
            {
                return score::cpp::make_unexpected(ready_condition.error());
            }
            result.ready_condition = std::move(ready_condition.value());
        }
        const std::optional<fb::Role> role = optionalScalarValue(fb_cp->role());
        if (role.has_value())
        {
            result.role = convertRole(*role);
        }
    }
    return result;
}

score::cpp::expected<Sandbox, IConfigLoader::Error> convertSandbox(
    const fb::Sandbox* fb_sb,
    SchedulingPriorityRanges& priority_ranges)
{
    SCORE_LANGUAGE_FUTURECPP_ASSERT_PRD_MESSAGE(fb_sb, "Sandbox must never be nullptr as it is required in the schema");
    auto uid = requireScalarInRange<uid_t>(fb_sb->uid(), "Sandbox::uid");
    if (!uid.has_value())
    {
        return score::cpp::make_unexpected(uid.error());
    }
    auto gid = requireScalarInRange<gid_t>(fb_sb->gid(), "Sandbox::gid");
    if (!gid.has_value())
    {
        return score::cpp::make_unexpected(gid.error());
    }
    auto scheduling_policy = requireSchedulingPolicy(fb_sb->scheduling_policy(), "Sandbox::scheduling_policy");
    if (!scheduling_policy.has_value())
    {
        return score::cpp::make_unexpected(scheduling_policy.error());
    }
    auto scheduling_priority = requireScalarValue(fb_sb->scheduling_priority(), "Sandbox::scheduling_priority");
    if (!scheduling_priority.has_value())
    {
        return score::cpp::make_unexpected(scheduling_priority.error());
    }
    auto supplementary_gids = convertGidVector(fb_sb->supplementary_group_ids());
    if (!supplementary_gids.has_value())
    {
        return score::cpp::make_unexpected(supplementary_gids.error());
    }
    Sandbox result{};
    result.uid = *uid;
    result.gid = *gid;
    result.supplementary_group_ids = std::move(*supplementary_gids);
    result.security_policy = fb_sb->security_policy() != nullptr
                                 ? std::optional<std::string>{fb_sb->security_policy()->str()}
                                 : std::nullopt;
    result.scheduling_policy = *scheduling_policy;
    result.scheduling_priority = clampSchedulingPriority(*scheduling_policy, *scheduling_priority, priority_ranges);
    auto rlimits = convertRlimits(fb_sb->rlimits());
    if (!rlimits.has_value())
    {
        return score::cpp::make_unexpected(rlimits.error());
    }
    result.rlimits = std::move(*rlimits);
    result.affinity_mask = optionalScalarValue(fb_sb->affinity_mask());
    const auto fb_umask = optionalScalarValue(fb_sb->umask());
    if (fb_umask.has_value())
    {
        constexpr std::uint32_t kMaxUmask{511U};  // 0777 in octal
        if (*fb_umask > kMaxUmask)
        {
            LM_LOG_ERROR() << "Sandbox::umask" << *fb_umask << "is out of valid range [ 0," << kMaxUmask << "]";
            return score::cpp::make_unexpected(IConfigLoader::Error::InvalidFormat);
        }
        result.umask = static_cast<mode_t>(*fb_umask);
    }
    return result;
}

score::cpp::expected<DeploymentConfig, IConfigLoader::Error> convertDeploymentConfig(const fb::DeploymentConfig* fb_dc)
{
    DeploymentConfig result{};
    if (fb_dc != nullptr)
    {
        auto ready_timeout = requireScalarValue(fb_dc->ready_timeout_ms(), "DeploymentConfig::ready_timeout_ms");
        if (!ready_timeout.has_value())
        {
            return score::cpp::make_unexpected(ready_timeout.error());
        }
        auto activation_attempts =
            requireScalarValue(fb_dc->activation_attempts(), "DeploymentConfig::activation_attempts");
        if (!activation_attempts.has_value())
        {
            return score::cpp::make_unexpected(activation_attempts.error());
        }
        if (*activation_attempts == 0U)
        {
            LM_LOG_ERROR() << "DeploymentConfig::activation_attempts must be at least 1";
            return score::cpp::make_unexpected(IConfigLoader::Error::InvalidFormat);
        }
        auto activation_retry_delay_ms =
            requireScalarValue(fb_dc->activation_retry_delay_ms(), "DeploymentConfig::activation_retry_delay_ms");
        if (!activation_retry_delay_ms.has_value())
        {
            return score::cpp::make_unexpected(activation_retry_delay_ms.error());
        }
        result.ready_timeout_ms = *ready_timeout;
        result.activation_attempts = *activation_attempts;
        result.activation_retry_delay_ms = *activation_retry_delay_ms;
        auto recovery_action = convertRecoveryAction(fb_dc->recovery_action());
        if (!recovery_action.has_value())
        {
            return score::cpp::make_unexpected(recovery_action.error());
        }
        result.recovery_action = std::move(*recovery_action);
    }
    return result;
}

score::cpp::expected<ProcessConfig, IConfigLoader::Error> convertProcessConfig(
    const fb::ComponentProperties* fb_cp,
    const fb::DeploymentConfig* fb_dc,
    SchedulingPriorityRanges& priority_ranges)
{
    SCORE_LANGUAGE_FUTURECPP_ASSERT_PRD_MESSAGE(fb_cp, "ComponentProperties must not be nullptr");
    SCORE_LANGUAGE_FUTURECPP_ASSERT_PRD_MESSAGE(fb_dc, "DeploymentConfig must not be nullptr");
    SCORE_LANGUAGE_FUTURECPP_ASSERT_PRD_MESSAGE(fb_cp->binary_name(), "Only a component with a process has one");

    // These settings are only required for a component with a process, so the schema cannot enforce them.
    if ((fb_dc->bin_dir() == nullptr) || (fb_dc->working_dir() == nullptr) || (fb_dc->sandbox() == nullptr))
    {
        LM_LOG_ERROR() << "DeploymentConfig::bin_dir, working_dir and sandbox are required for a process";
        return score::cpp::make_unexpected(IConfigLoader::Error::InvalidFormat);
    }
    auto shutdown_timeout = requireScalarValue(fb_dc->shutdown_timeout_ms(), "DeploymentConfig::shutdown_timeout_ms");
    if (!shutdown_timeout.has_value())
    {
        return score::cpp::make_unexpected(shutdown_timeout.error());
    }

    ProcessConfig result{};
    result.process_command = ProcessCommand{
        fb_dc->bin_dir()->str() + "/" + fb_cp->binary_name()->str(), convertStringVector(fb_cp->process_arguments())};
    result.working_dir = fb_dc->working_dir()->str();
    result.environmental_variables = convertEnvironmentalVariables(fb_dc->environmental_variables());
    result.shutdown_timeout_ms = *shutdown_timeout;
    auto sandbox = convertSandbox(fb_dc->sandbox(), priority_ranges);
    if (!sandbox.has_value())
    {
        return score::cpp::make_unexpected(sandbox.error());
    }
    result.sandbox = std::move(*sandbox);

    // Absent means not supervised.
    if (fb_cp->alive_supervision() != nullptr)
    {
        auto alive_sup = convertComponentAliveSupervision(fb_cp->alive_supervision());
        if (!alive_sup.has_value())
        {
            return score::cpp::make_unexpected(alive_sup.error());
        }
        result.alive_supervision = std::move(*alive_sup);
    }
    return result;
}

namespace
{

/// @brief Check that a component without a process sets none of the settings which only make sense for a process.
bool isValidWithoutProcess(const fb::ComponentProperties& fb_cp, const ComponentProperties& properties)
{
    const ReadyCondition& ready_condition = properties.ready_condition;
    if (std::holds_alternative<ProcessStarted>(ready_condition) ||
        std::holds_alternative<RunningReported>(ready_condition) ||
        std::holds_alternative<ProcessExited>(ready_condition))
    {
        LM_LOG_ERROR() << "ReadyCondition process_started, running_reported and process_exited require binary_name";
        return false;
    }
    if (isCleanExitAllowed(ready_condition))
    {
        LM_LOG_ERROR() << "ReadyCondition clean_exit_allowed requires binary_name";
        return false;
    }
    if ((fb_cp.process_arguments() != nullptr) || (fb_cp.alive_supervision() != nullptr) || properties.role.has_value())
    {
        LM_LOG_ERROR() << "ComponentProperties::process_arguments, alive_supervision and role require binary_name";
        return false;
    }
    return true;
}

}  // namespace

score::cpp::expected<ComponentConfig, IConfigLoader::Error> convertComponent(
    const fb::Component* fb_comp,
    SchedulingPriorityRanges& priority_ranges)
{
    ComponentConfig result{};
    if (fb_comp != nullptr)
    {
        SCORE_LANGUAGE_FUTURECPP_ASSERT_PRD_MESSAGE(
            fb_comp->name(), "Component::name must never be nullptr as it is required in the schema");
        SCORE_LANGUAGE_FUTURECPP_ASSERT_PRD_MESSAGE(
            fb_comp->component_properties(),
            "Component::component_properties must never be nullptr as it is required in the schema");
        SCORE_LANGUAGE_FUTURECPP_ASSERT_PRD_MESSAGE(
            fb_comp->deployment_config(),
            "Component::deployment_config must never be nullptr as it is required in the schema");
        result.name = fb_comp->name()->str();
        const fb::ComponentProperties* const fb_cp = fb_comp->component_properties();
        auto component_properties = convertComponentProperties(fb_cp);
        if (!component_properties.has_value())
        {
            LM_LOG_ERROR() << "Invalid component_properties for Component '" << result.name << "'";
            return score::cpp::make_unexpected(component_properties.error());
        }
        result.component_properties = std::move(*component_properties);
        auto deployment_config = convertDeploymentConfig(fb_comp->deployment_config());
        if (!deployment_config.has_value())
        {
            LM_LOG_ERROR() << "Invalid deployment_config for Component '" << result.name << "'";
            return score::cpp::make_unexpected(deployment_config.error());
        }
        result.deployment_config = std::move(*deployment_config);

        // The ready timeout counts from process start and includes the delay.
        const auto* const delay = std::get_if<Delay>(&result.component_properties.ready_condition);
        if ((delay != nullptr) &&
            (delay->delay >= std::chrono::milliseconds{result.deployment_config.ready_timeout_ms}))
        {
            LM_LOG_ERROR() << "Delay::delay_ms of Component '" << result.name
                           << "' must be less than DeploymentConfig::ready_timeout_ms";
            return score::cpp::make_unexpected(IConfigLoader::Error::InvalidFormat);
        }

        // A component runs a process if and only if binary_name is set.
        if (fb_cp->binary_name() == nullptr)
        {
            if (!isValidWithoutProcess(*fb_cp, result.component_properties))
            {
                LM_LOG_ERROR() << "Invalid settings for Component '" << result.name << "' without a process";
                return score::cpp::make_unexpected(IConfigLoader::Error::InvalidFormat);
            }
            return result;
        }

        auto process = convertProcessConfig(fb_cp, fb_comp->deployment_config(), priority_ranges);
        if (!process.has_value())
        {
            LM_LOG_ERROR() << "Invalid process settings for Component '" << result.name << "'";
            return score::cpp::make_unexpected(process.error());
        }
        result.process = std::move(*process);
    }
    return result;
}

score::cpp::expected<RunTargetConfig, IConfigLoader::Error> convertRunTarget(const fb::RunTarget* fb_rt)
{
    RunTargetConfig result{};
    if (fb_rt != nullptr)
    {
        SCORE_LANGUAGE_FUTURECPP_ASSERT_PRD_MESSAGE(
            fb_rt->name(), "RunTarget::name must never be nullptr as it is required in the schema");
        SCORE_LANGUAGE_FUTURECPP_ASSERT_PRD_MESSAGE(
            fb_rt->recovery_action(),
            "RunTarget::recovery_action must never be nullptr as it is required in the schema");
        auto transition_timeout =
            requireScalarValue(fb_rt->transition_timeout_ms(), "RunTarget::transition_timeout_ms");
        if (!transition_timeout.has_value())
        {
            return score::cpp::make_unexpected(transition_timeout.error());
        }
        result.name = fb_rt->name()->str();
        result.depends_on = convertStringVector(fb_rt->depends_on());
        result.transition_timeout_ms = *transition_timeout;
        result.recovery_action = convertRequiredSwitchRunTargetAction(fb_rt->recovery_action());
    }
    return result;
}

score::cpp::expected<FallbackRunTargetConfig, IConfigLoader::Error> convertFallbackRunTarget(
    const fb::FallbackRunTarget* fb_frt)
{
    FallbackRunTargetConfig result{};
    if (fb_frt != nullptr)
    {
        auto transition_timeout =
            requireScalarValue(fb_frt->transition_timeout_ms(), "FallbackRunTarget::transition_timeout_ms");
        if (!transition_timeout.has_value())
        {
            return score::cpp::make_unexpected(transition_timeout.error());
        }
        result.depends_on = convertStringVector(fb_frt->depends_on());
        result.transition_timeout_ms = *transition_timeout;
    }
    return result;
}

score::cpp::expected<AliveSupervisionConfig, IConfigLoader::Error> convertAliveSupervision(
    const fb::AliveSupervision* fb_as)
{
    if (fb_as == nullptr)
    {
        return AliveSupervisionConfig{};
    }
    auto evaluation_cycle = requireScalarValue(fb_as->evaluation_cycle_ms(), "AliveSupervision::evaluation_cycle_ms");
    if (!evaluation_cycle.has_value())
    {
        return score::cpp::make_unexpected(evaluation_cycle.error());
    }
    return AliveSupervisionConfig{*evaluation_cycle, fb_as->enabled()};
}

score::cpp::expected<std::vector<ComponentConfig>, IConfigLoader::Error> convertComponents(
    const ::flatbuffers::Vector<::flatbuffers::Offset<fb::Component>>* fb_components)
{
    std::vector<ComponentConfig> components;
    components.reserve(fb_components->size());
    // Shared by all components, so the OS is asked only once for the priority range of each scheduling policy.
    SchedulingPriorityRanges priority_ranges;
    for (const auto* comp : *fb_components)
    {
        if (comp != nullptr)
        {
            auto component = convertComponent(comp, priority_ranges);
            if (!component.has_value())
            {
                LM_LOG_ERROR() << "Failed to load configuration for Component '" << safeString(comp->name()) << "'";
                return score::cpp::make_unexpected(component.error());
            }
            components.emplace_back(std::move(*component));
        }
    }
    return components;
}

score::cpp::expected<std::vector<RunTargetConfig>, IConfigLoader::Error> convertRunTargets(
    const ::flatbuffers::Vector<::flatbuffers::Offset<fb::RunTarget>>* fb_run_targets)
{
    std::vector<RunTargetConfig> run_targets;
    run_targets.reserve(fb_run_targets->size());
    for (const auto* rt : *fb_run_targets)
    {
        if (rt != nullptr)
        {
            auto run_target = convertRunTarget(rt);
            if (!run_target.has_value())
            {
                LM_LOG_ERROR() << "Failed to load configuration for Run Target '" << safeString(rt->name()) << "'";
                return score::cpp::make_unexpected(run_target.error());
            }
            run_targets.emplace_back(std::move(*run_target));
        }
    }
    return run_targets;
}

}  // namespace score::mw::lifecycle::internal::configuration
