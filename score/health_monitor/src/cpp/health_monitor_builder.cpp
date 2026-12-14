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

#include "score/health_monitor/health_monitor_builder.h"

#include "score/filesystem/path.h"
#include "score/health_monitor/error.h"
#include "score/health_monitor/src/cpp/configuration/json_configuration_loader.h"
#include "score/health_monitor/src/cpp/internal/health_monitor_config.h"
#include "score/health_monitor/src/cpp/internal/health_monitor_impl.h"
#include "score/health_monitor/src/cpp/internal/log_string.h"
#include "score/health_monitor/src/cpp/internal/logger.h"
#include "score/health_monitor/supervisor_client.h"
#include "score/health_monitor/tag.h"
#include "score/health_monitor/time_range.h"
#include "score/mw/log/log_stream.h"
#include "score/mw/log/log_types.h"
#include "score/mw/log/logger.h"
#include "score/os/time.h"
#include "score/result/error.h"
#include "score/result/result.h"

#include <score/utility.hpp>

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace score::health_monitor
{

namespace
{

/// @brief Loads the configuration file `file_name` with the loader of its extension.
/// The extension is checked before the file is opened.
/// @return The configuration, an error of `JsonConfigurationLoader::Load()`, or this error:
/// `ErrorCode::kInvalidConfiguration` if `file_name` does not end in `.json`, e.g. a FlatBuffers `.bin` file.
score::Result<details::HealthMonitorConfig> LoadConfiguration(const std::string_view file_name) noexcept
{
    const std::string_view kJsonExtension{".json"};
    // Extension of a FlatBuffers configuration file, as the `flatc` rules of this repository write it.
    const std::string_view kFlatBuffersExtension{".bin"};

    const score::filesystem::Path path{std::string{file_name}};
    const score::filesystem::Path extension{path.Extension()};
    if (extension.Native() == kJsonExtension)
    {
        return details::JsonConfigurationLoader{}.Load(file_name);
    }

    if (extension.Native() == kFlatBuffersExtension)
    {
        // TODO: load FlatBuffers configuration files.
        details::GetLogger().LogError() << "The configuration file" << details::ToLogString(file_name)
                                        << "is a FlatBuffers file, which is not supported yet";
        return score::MakeUnexpected<details::HealthMonitorConfig>(MakeError(ErrorCode::kInvalidConfiguration));
    }

    details::GetLogger().LogError() << "The configuration file" << details::ToLogString(file_name) << "does not end in"
                                    << details::ToLogString(kJsonExtension);
    return score::MakeUnexpected<details::HealthMonitorConfig>(MakeError(ErrorCode::kInvalidConfiguration));
}

/// @brief Creates the health monitor from `config`, or passes on its error.
score::Result<std::unique_ptr<HealthMonitor>> Create(score::Result<details::HealthMonitorConfig>&& config) noexcept
{
    if (!config.has_value())
    {
        return score::MakeUnexpected<std::unique_ptr<HealthMonitor>>(config.error());
    }

    auto health_monitor =
        details::HealthMonitorImpl::Create(*std::move(config), SupervisorClient::Create(), score::os::Time::instance());
    if (!health_monitor.has_value())
    {
        return score::MakeUnexpected<std::unique_ptr<HealthMonitor>>(health_monitor.error());
    }

    return std::unique_ptr<HealthMonitor>{*std::move(health_monitor)};
}

}  // namespace

score::Result<std::unique_ptr<HealthMonitor>> HealthMonitorBuilder::Load() noexcept
{
    return Create(LoadConfiguration("./etc/hmon_config.json"));
}

score::Result<std::unique_ptr<HealthMonitor>> HealthMonitorBuilder::Load(const std::string_view file_name) noexcept
{
    return Create(LoadConfiguration(file_name));
}

HealthMonitorBuilder HealthMonitorBuilder::AddDeadlineMonitor(
    const MonitorTagView tag,
    DeadlineMonitorBuilder&& monitor) && noexcept
{
    score::cpp::ignore = config_.deadline_monitors.emplace_back(
        details::DeadlineMonitorConfig{MonitorTag{tag}, std::move(monitor.deadlines_)});
    return std::move(*this);
}

HealthMonitorBuilder HealthMonitorBuilder::AddHeartbeatMonitor(
    const MonitorTagView tag,
    HeartbeatMonitorBuilder&& monitor) && noexcept
{
    score::cpp::ignore =
        config_.heartbeat_monitors.emplace_back(details::HeartbeatMonitorConfig{MonitorTag{tag}, monitor.range_});
    return std::move(*this);
}

HealthMonitorBuilder HealthMonitorBuilder::AddLogicMonitor(
    const MonitorTagView tag,
    LogicMonitorBuilder&& monitor) && noexcept
{
    score::cpp::ignore = config_.logic_monitors.emplace_back(
        details::LogicMonitorConfig{MonitorTag{tag}, std::move(monitor.initial_state_), std::move(monitor.states_)});
    return std::move(*this);
}

HealthMonitorBuilder HealthMonitorBuilder::WithSupervisorApiCycle(const std::chrono::milliseconds cycle) && noexcept
{
    config_.supervisor_api_cycle = cycle;
    return std::move(*this);
}

HealthMonitorBuilder HealthMonitorBuilder::WithInternalProcessingCycle(
    const std::chrono::milliseconds cycle) && noexcept
{
    config_.internal_processing_cycle = cycle;
    return std::move(*this);
}

HealthMonitorBuilder HealthMonitorBuilder::WithThreadParameters(ThreadParameters&& thread_parameters) && noexcept
{
    config_.thread_parameters = std::move(thread_parameters);
    return std::move(*this);
}

score::Result<std::unique_ptr<HealthMonitor>> HealthMonitorBuilder::Build() && noexcept
{
    return Create(std::move(config_));
}

}  // namespace score::health_monitor
