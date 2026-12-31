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
#include "score/mw/launch_manager/common/log.hpp"
#include "score/mw/launch_manager/watchdog/watchdog_factory.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <memory>

namespace score::mw::lifecycle::watchdog
{

bool DefaultWatchdog::init() noexcept
{
    fd_ = shm_open("/launch_manager_watchdog", O_CREAT | O_EXCL | O_RDWR | O_CLOEXEC, 0);

    if (fd_ == -1)
    {
        LM_LOG_ERROR() << "Could not open heartbeat shared memory";
        return false;
    }

    if (shm_unlink("/launch_manager_watchdog") == -1)
    {
        LM_LOG_ERROR() << "Could not unlink heartbeat shared memory";
        deinit();
        return false;
    }

    if (ftruncate(fd_, sizeof(unsigned long)) == -1)
    {
        LM_LOG_ERROR() << "Could not resize heartbeat shared memory";
        deinit();
        return false;
    }

    ptr_ = mmap(nullptr, sizeof(unsigned long), PROT_WRITE, MAP_SHARED, fd_, 0);

    if (ptr_ == MAP_FAILED)
    {
        LM_LOG_ERROR() << "Could not map heartbeart shared memory";
        deinit();
        return false;
    }

    return true;
}

void DefaultWatchdog::serviceWatchdog() noexcept
{
    SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE(ptr_ != MAP_FAILED, "Watchdog must be initialised before service");

    ++*static_cast<unsigned long*>(ptr_);
}

void DefaultWatchdog::deinit() noexcept
{
    if (ptr_ != MAP_FAILED)
    {
        if (munmap(ptr_, sizeof(unsigned long)) == -1)
        {
            LM_LOG_ERROR() << "Could not unmap heartbeat shared memory";
        }
        ptr_ = MAP_FAILED;
    }

    if (fd_ != -1)
    {
        if (close(fd_) == -1)
        {
            LM_LOG_ERROR() << "Could not close heartbeat shared memory";
        }
        fd_ = -1;
    }
}

int DefaultWatchdog::getFd() const noexcept
{
    return fd_;
}

std::unique_ptr<IWatchdog> createWatchdog(int /*argc*/, const char* /*argv*/[])
{
    return std::make_unique<DefaultWatchdog>();
}

}  // namespace score::mw::lifecycle::watchdog
