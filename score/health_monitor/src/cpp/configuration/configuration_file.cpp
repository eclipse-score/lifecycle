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

#include "score/health_monitor/src/cpp/configuration/json_configuration_loader.h"
#include "score/health_monitor/src/cpp/internal/health_monitor_config.h"
#include "score/result/result.h"

#include <string_view>

namespace score::health_monitor::details
{

score::Result<HealthMonitorConfig> LoadConfigurationFile(const std::string_view file_name) noexcept
{
    return JsonConfigurationLoader{}.Load(file_name);
}

}  // namespace score::health_monitor::details
