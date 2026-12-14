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
#ifndef SCORE_HEALTH_MONITOR_CONFIGURATION_CONFIGURATION_FILE_H
#define SCORE_HEALTH_MONITOR_CONFIGURATION_CONFIGURATION_FILE_H

#include "score/health_monitor/src/cpp/internal/health_monitor_config.h"
#include "score/result/result.h"

#include <string_view>

namespace score::health_monitor::details
{

/// @brief Configuration file that `HealthMonitorBuilder::Load()` reads, relative to the working directory.
const std::string_view kDefaultConfigurationFile{"./etc/hmon_config.json"};

/// @brief Loads the configuration file `file_name` with the loader of its extension.
/// A `.json` file goes to `JsonConfigurationLoader`.
/// The extension is checked before the file is opened.
/// @return The configuration, an error of `JsonConfigurationLoader::Load()`, or this error:
/// `ErrorCode::kInvalidConfiguration` if `file_name` does not end in `.json`, e.g. a FlatBuffers `.bin` file.
score::Result<HealthMonitorConfig> LoadConfigurationFile(const std::string_view file_name) noexcept;

}  // namespace score::health_monitor::details

#endif  // SCORE_HEALTH_MONITOR_CONFIGURATION_CONFIGURATION_FILE_H
