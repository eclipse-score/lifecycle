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

#include "score/mw/launch_manager/watchdog/default/default_watchdog.hpp"
#include "score/assert.hpp"
#include "score/memory/shared/i_shared_memory_resource.h"
#include "score/memory/shared/shared_memory_factory.h"
#include "score/mw/launch_manager/common/log.hpp"
#include "score/mw/launch_manager/watchdog/iwatchdog.hpp"
#include "score/mw/launch_manager/watchdog/watchdog_factory.hpp"

#include <memory>
#include <new>
#include <string>

namespace
{

using score::memory::shared::ISharedMemoryResource;
using score::memory::shared::SharedMemoryFactory;

}  // namespace

namespace score::mw::lifecycle::watchdog
{

DefaultWatchdog::DefaultWatchdog(std::string&& heartbeat_path) noexcept : heartbeat_path_(heartbeat_path)
{
}

bool DefaultWatchdog::init() noexcept
{
    SharedMemoryFactory::RemoveStaleArtefacts(heartbeat_path_);

    heartbeat_resource_ = SharedMemoryFactory::Create(
        heartbeat_path_,
        [](std::shared_ptr<ISharedMemoryResource> resource) {
            static_cast<void>(resource->construct<Heartbeat>());
        },
        sizeof(Heartbeat),
        SharedMemoryFactory::WorldReadable{});

    if (heartbeat_resource_ == nullptr)
    {
        LM_LOG_ERROR() << "Could not create heartbeat shared memory" << heartbeat_path_;
        return false;
    }

    heartbeat_ = static_cast<Heartbeat*>(heartbeat_resource_->getUsableBaseAddress());

    return true;
}

void DefaultWatchdog::serviceWatchdog() noexcept
{
    SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE(heartbeat_ != nullptr, "Watchdog must be initialised before service");

    ++*heartbeat_;
}

void DefaultWatchdog::deinit() noexcept
{
    heartbeat_ = nullptr;

    if (heartbeat_resource_ != nullptr)
    {
        SharedMemoryFactory::Remove(heartbeat_path_);
        heartbeat_resource_.reset();
    }
}

int DefaultWatchdog::getFd() const noexcept
{
    if (heartbeat_resource_ == nullptr)
    {
        return -1;
    }
    else
    {
        return heartbeat_resource_->GetFileDescriptor();
    }
}

std::unique_ptr<IWatchdog> createWatchdog(int /*argc*/, const char* /*argv*/[])
{
    return std::make_unique<DefaultWatchdog>("/launch_manager_watchdog");
}

}  // namespace score::mw::lifecycle::watchdog
