// *******************************************************************************
// Copyright (c) 2026 Contributors to the Eclipse Foundation
//
// See the NOTICE file(s) distributed with this work for additional
// information regarding copyright ownership.
//
// This program and the accompanying materials are made available under the
// terms of the Apache License Version 2.0 which is available at
// https://www.apache.org/licenses/LICENSE-2.0
//
// SPDX-License-Identifier: Apache-2.0
// *******************************************************************************
#ifndef SCORE_HEALTH_MONITOR_CONFIGURATION_CONFIGURATION_LOADER_H
#define SCORE_HEALTH_MONITOR_CONFIGURATION_CONFIGURATION_LOADER_H

#include "score/health_monitor/src/cpp/internal/health_monitor_config.h"
#include "score/result/result.h"

#include <cstdint>
#include <string_view>

namespace score::health_monitor::details
{

/// @brief `schema_version` that the loaders support.
constexpr std::uint32_t kSupportedSchemaVersion{1U};

/// @brief Schema default of `supervisor_api_cycle_ms`.
/// It equals the builder default.
constexpr std::uint32_t kDefaultSupervisorApiCycleMs{500U};

/// @brief Schema default of `internal_processing_cycle_ms`.
/// It equals the builder default.
constexpr std::uint32_t kDefaultInternalProcessingCycleMs{100U};

/// @brief Loads the configuration from a file of one format.
/// Each format has its own implementation.
class ConfigurationLoader
{
  public:
    ConfigurationLoader() noexcept = default;
    virtual ~ConfigurationLoader();

    /// @brief Loads the configuration file `file_name`.
    /// @return The configuration, or an error of the implementation.
    virtual score::Result<HealthMonitorConfig> Load(const std::string_view file_name) const noexcept = 0;

  protected:
    ConfigurationLoader(const ConfigurationLoader&) noexcept = default;
    ConfigurationLoader(ConfigurationLoader&&) noexcept = default;
    ConfigurationLoader& operator=(const ConfigurationLoader&) noexcept = default;
    ConfigurationLoader& operator=(ConfigurationLoader&&) noexcept = default;
};

}  // namespace score::health_monitor::details

#endif  // SCORE_HEALTH_MONITOR_CONFIGURATION_CONFIGURATION_LOADER_H
