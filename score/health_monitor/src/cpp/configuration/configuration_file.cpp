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
#include "score/health_monitor/src/cpp/configuration/configuration_file.h"

#include "score/filesystem/path.h"
#include "score/health_monitor/error.h"
#include "score/health_monitor/src/cpp/configuration/json_configuration_loader.h"
#include "score/health_monitor/src/cpp/internal/health_monitor_config.h"
#include "score/health_monitor/src/cpp/internal/log_string.h"
#include "score/health_monitor/src/cpp/internal/logger.h"
#include "score/mw/log/log_stream.h"
#include "score/mw/log/log_types.h"
#include "score/mw/log/logger.h"
#include "score/result/result.h"

#include <string>
#include <string_view>

namespace score::health_monitor::details
{

namespace
{

/// @brief Extension of a JSON configuration file.
const std::string_view kJsonExtension{".json"};

/// @brief Extension of a FlatBuffers configuration file, as the `flatc` rules of this repository write it.
const std::string_view kFlatBuffersExtension{".bin"};

}  // namespace

score::Result<HealthMonitorConfig> LoadConfigurationFile(const std::string_view file_name) noexcept
{
    const score::filesystem::Path path{std::string{file_name}};
    const score::filesystem::Path extension{path.Extension()};
    if (extension.Native() == kJsonExtension)
    {
        return JsonConfigurationLoader{}.Load(file_name);
    }

    if (extension.Native() == kFlatBuffersExtension)
    {
        // TODO: load FlatBuffers configuration files.
        GetLogger().LogError() << "The configuration file" << ToLogString(file_name)
                               << "is a FlatBuffers file, which is not supported yet";
        return score::MakeUnexpected<HealthMonitorConfig>(MakeError(ErrorCode::kInvalidConfiguration));
    }

    GetLogger().LogError() << "The configuration file" << ToLogString(file_name) << "does not end in"
                           << ToLogString(kJsonExtension);
    return score::MakeUnexpected<HealthMonitorConfig>(MakeError(ErrorCode::kInvalidConfiguration));
}

}  // namespace score::health_monitor::details
