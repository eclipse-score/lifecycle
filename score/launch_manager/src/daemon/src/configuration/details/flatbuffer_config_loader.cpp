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

#include "score/mw/launch_manager/configuration/flatbuffer_config_loader.hpp"

#include <score/assert.hpp>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "flatbuffers/string.h"
#include "flatbuffers/verifier.h"
#include "score/launch_manager/src/daemon/src/configuration/details/flatbuffer_type_converters.hpp"
#include "score/launch_manager/src/daemon/src/configuration/details/lm_flatcfg_generated.h"
#include "score/mw/launch_manager/common/constants.hpp"
#include "score/mw/launch_manager/common/log.hpp"
#include "score/mw/launch_manager/configuration/component_config.hpp"
#include "score/mw/launch_manager/configuration/config.hpp"
#include "score/mw/launch_manager/configuration/iconfig_loader.hpp"
#include "score/os/errno.h"

namespace score::mw::lifecycle::internal::configuration
{

namespace details
{

IConfigLoader::Error mapOsError(const score::os::Error& error)
{
    if (error == score::os::Error::Code::kNoSuchFileOrDirectory)
    {
        return IConfigLoader::Error::FileNotFound;
    }
    if (error == score::os::Error::Code::kPermissionDenied)
    {
        return IConfigLoader::Error::InsufficientPermission;
    }
    return IConfigLoader::Error::GeneralError;
}

std::optional<IConfigLoader::Error> validateSchemaVersion(const fb::LaunchManagerConfig* config)
{
    if (!config->schema_version().has_value())
    {
        LM_LOG_ERROR() << "LaunchManagerConfig::schema_version is required but missing";
        return IConfigLoader::Error::InvalidFormat;
    }
    if (*config->schema_version() != FlatbufferConfigLoader::kExpectedSchemaVersion)
    {
        LM_LOG_ERROR() << "LaunchManagerConfig::schema_version" << *config->schema_version()
                       << "does not match the supported version" << FlatbufferConfigLoader::kExpectedSchemaVersion;
        return IConfigLoader::Error::UnsupportedVersion;
    }
    return std::nullopt;
}

/// @brief Checks if all required fields are present.
/// @warning This method asserts if a config field is missing.
void validateRequiredFields(const fb::LaunchManagerConfig* config)
{
    SCORE_LANGUAGE_FUTURECPP_ASSERT_PRD_MESSAGE(
        config->initial_run_target(),
        "LaunchManagerConfig::initial_run_target must never be nullptr as it is required in the schema");
    SCORE_LANGUAGE_FUTURECPP_ASSERT_PRD_MESSAGE(
        config->components(), "LaunchManagerConfig::components must never be nullptr as it is required in the schema");
    SCORE_LANGUAGE_FUTURECPP_ASSERT_PRD_MESSAGE(
        config->run_targets(),
        "LaunchManagerConfig::run_targets must never be nullptr as it is required in the schema");
    SCORE_LANGUAGE_FUTURECPP_ASSERT_PRD_MESSAGE(
        config->fallback_run_target(),
        "LaunchManagerConfig::fallback_run_target must never be nullptr as it is required in the schema");
    SCORE_LANGUAGE_FUTURECPP_ASSERT_PRD_MESSAGE(
        config->alive_supervision(),
        "LaunchManagerConfig::alive_supervision must never be nullptr as it is required in the schema");
}

/// @brief Applies the global alive supervision switch: no component is supervised, whatever it configures.
/// @details A process that configures alive supervision is told by kAliveSupervisionGloballyDisabledEnvVar that
/// only the global switch turned it off, so that its Alive instances do not fail without the alive interface.
void disableAliveSupervision(std::vector<ComponentConfig>& components)
{
    LM_LOG_WARN() << "Alive supervision is disabled for all components by the global switch";
    for (auto& component : components)
    {
        auto* const process = std::get_if<ProcessConfig>(&component.process);
        if ((process != nullptr) && process->alive_supervision.has_value())
        {
            process->alive_supervision.reset();
            process->environmental_variables.add(kAliveSupervisionGloballyDisabledEnvVar, "1");
        }
    }
}

score::cpp::expected<Config, IConfigLoader::Error> parseFlatbuffer(const std::vector<uint8_t>& buffer)
{
    ::flatbuffers::Verifier verifier(buffer.data(), buffer.size());
    if (!fb::VerifyLaunchManagerConfigBuffer(verifier))
    {
        return score::cpp::make_unexpected(IConfigLoader::Error::InvalidFormat);
    }

    const auto* config = fb::GetLaunchManagerConfig(buffer.data());
    if (config == nullptr)
    {
        return score::cpp::make_unexpected(IConfigLoader::Error::InvalidFormat);
    }

    if (auto error = validateSchemaVersion(config))
    {
        return score::cpp::make_unexpected(*error);
    }

    validateRequiredFields(config);

    ConfigBuilder builder;
    builder.setInitialRunTarget(config->initial_run_target()->str());

    // Convert alive supervision first, as its global switch applies to the components
    auto alive_sup = convertAliveSupervision(config->alive_supervision());
    if (!alive_sup.has_value())
    {
        LM_LOG_ERROR() << "Failed to load configuration for AliveSupervision";
        return score::cpp::make_unexpected(alive_sup.error());
    }

    // Convert components
    auto components = convertComponents(config->components());
    if (!components.has_value())
    {
        return score::cpp::make_unexpected(components.error());
    }
    if (!alive_sup->enabled)
    {
        disableAliveSupervision(*components);
    }
    builder.setComponents(std::move(*components));

    // Convert Run Targets
    auto run_targets = convertRunTargets(config->run_targets());
    if (!run_targets.has_value())
    {
        return score::cpp::make_unexpected(run_targets.error());
    }
    builder.setRunTargets(std::move(*run_targets));

    // Convert fallback Run Target
    auto fallback = convertFallbackRunTarget(config->fallback_run_target());
    if (!fallback.has_value())
    {
        LM_LOG_ERROR() << "Failed to load configuration for FallbackRunTarget";
        return score::cpp::make_unexpected(fallback.error());
    }
    builder.setFallbackRunTarget(std::move(*fallback));

    builder.setAliveSupervision(std::move(*alive_sup));

    // Convert worker threads
    if (!config->worker_threads().has_value())
    {
        LM_LOG_ERROR() << "LaunchManagerConfig::worker_threads is required but missing";
        return score::cpp::make_unexpected(IConfigLoader::Error::InvalidFormat);
    }
    const std::uint32_t worker_threads = *config->worker_threads();
    if ((worker_threads < FlatbufferConfigLoader::kMinWorkerThreads) ||
        (worker_threads > FlatbufferConfigLoader::kMaxWorkerThreads))
    {
        LM_LOG_ERROR() << "LaunchManagerConfig::worker_threads must be between"
                       << FlatbufferConfigLoader::kMinWorkerThreads << "and"
                       << FlatbufferConfigLoader::kMaxWorkerThreads << "but is" << worker_threads;
        return score::cpp::make_unexpected(IConfigLoader::Error::InvalidFormat);
    }
    builder.setWorkerThreads(worker_threads);

    return builder.build();
}

}  // namespace details

}  // namespace score::mw::lifecycle::internal::configuration
