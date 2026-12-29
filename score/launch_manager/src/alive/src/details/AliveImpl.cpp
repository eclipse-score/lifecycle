/********************************************************************************
 * Copyright (c) 2025 Contributors to the Eclipse Foundation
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

#include "score/mw/launch_manager/alive_monitor/details/AliveImpl.h"

#include <sys/types.h>
#include <unistd.h>
#include <stdlib.h>
#include <stdexcept>
#include <utility>

#include "score/mw/launch_manager/alive_monitor/details/timers/Timers_OsClock.hpp"
#include "score/mw/launch_manager/common/log.hpp"

namespace score::mw::lifecycle
{

AliveImpl::AliveImpl(
    const std::string_view& f_instanceSpecifier_r,
    std::unique_ptr<CheckpointIpcClient> f_ipcClient) noexcept(false)
    : instance_specifier_path_(f_instanceSpecifier_r), ipc_client_(std::move(f_ipcClient))
{
    connectToAliveMonitor();
}

void AliveImpl::ReportCheckpoint() const noexcept(true)
{
    (void)ipc_client_->sendEmplace(internal::saf::timers::OsClock::getMonotonicSystemClock());
}

void AliveImpl::connectToAliveMonitor(void) noexcept(false)
{
    const auto ipc_path_res = readInterfacePath();
    if (ipc_path_res == std::nullopt)
    {
        if (isSupervisionGloballyDisabled())
        {
            // The IPC client stays unconnected, so ReportCheckpoint() does nothing.
            LM_LOG_WARN() << "Alive supervision is disabled by the global switch, the alive notifications of the Alive "
                             "instance ("
                          << instance_specifier_path_ << ") are ignored";
            return;
        }
        LM_LOG_ERROR() << "Failed to load interface path for Alive instance (" << instance_specifier_path_ << ")";
        throw std::runtime_error("Failed to get interface path");
    }
    CheckpointIpcClient::EIpcInitResult initResult{ipc_client_->init(ipc_path_res.value())};
    if (initResult == CheckpointIpcClient::EIpcInitResult::kOk)
    {
        return;
    }
    else if (initResult == CheckpointIpcClient::EIpcInitResult::kPermissionDenied)
    {
        const uid_t uid{geteuid()};
        LM_LOG_ERROR() << "Connection to Alive Monitor failed (permission denied for effective uid" << uid
                       << "), for the Alive instance (" << instance_specifier_path_ << ")";
        return;
    }
    LM_LOG_ERROR() << "Connection to Alive Monitor failed, for the Alive instance (" << instance_specifier_path_ << ")";
}

std::optional<std::string_view> AliveImpl::readInterfacePath() noexcept
{
    // The constant is a string literal, so data() is null-terminated.
    const char* if_path{getenv(internal::kAliveInterfacePathEnvVar.data())};
    if (if_path == nullptr || if_path[0] == '\0')
    {
        return std::nullopt;
    }
    return {if_path};
}

bool AliveImpl::isSupervisionGloballyDisabled() noexcept
{
    // The constant is a string literal, so data() is null-terminated.
    const char* disabled{getenv(internal::kAliveSupervisionGloballyDisabledEnvVar.data())};
    return (disabled != nullptr) && (std::string_view{disabled} == "1");
}

}  // namespace score::mw::lifecycle
