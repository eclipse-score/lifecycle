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

#include "score/health_monitor/src/cpp/configuration/configuration_file.h"
#include "score/health_monitor/src/cpp/internal/health_monitor_config.h"
#include "score/health_monitor/src/cpp/internal/health_monitor_impl.h"
#include "score/health_monitor/supervisor_client.h"
#include "score/health_monitor/tag.h"
#include "score/health_monitor/time_range.h"
#include "score/os/time.h"
#include "score/result/error.h"

#include <score/utility.hpp>

#include <utility>
#include <vector>

namespace score::health_monitor
{

score::Result<std::unique_ptr<HealthMonitor>> HealthMonitorBuilder::Load() noexcept
{
    return Load(details::kDefaultConfigurationFile);
}

score::Result<std::unique_ptr<HealthMonitor>> HealthMonitorBuilder::Load(const std::string_view file_name) noexcept
{
    score::Result<details::HealthMonitorConfig> config{details::LoadConfigurationFile(file_name)};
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
    auto health_monitor =
        details::HealthMonitorImpl::Create(std::move(config_), SupervisorClient::Create(), score::os::Time::instance());
    if (!health_monitor.has_value())
    {
        return score::MakeUnexpected<std::unique_ptr<HealthMonitor>>(health_monitor.error());
    }

    return std::unique_ptr<HealthMonitor>{*std::move(health_monitor)};
}

}  // namespace score::health_monitor
