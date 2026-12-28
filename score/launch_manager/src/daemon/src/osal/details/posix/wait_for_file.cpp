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

#include <score/stop_token.hpp>
#include <errno.h>
#include <algorithm>
#include <chrono>
#include <string>
#include <vector>

#include "score/concurrency/interruptible_wait.h"
#include "score/mw/launch_manager/configuration/component_config.hpp"
#include "score/mw/launch_manager/osal/return_types.hpp"
#include "score/mw/launch_manager/osal/wait_for_file.hpp"
#include "score/os/errno.h"
#include "score/os/stat.h"

namespace score::mw::lifecycle::internal::osal
{

OsalReturnType FileWaiter::waitForFile(
    const std::vector<std::string>& paths,
    configuration::FileExistenceState condition,
    std::chrono::milliseconds timeout,
    std::chrono::milliseconds poll_interval,
    const score::cpp::stop_token& stop_token) const
{
    // note: QNX has a wait_for API, however using the API call we wouldn't be
    // able to check the stop_token between stat calls.

    const bool wait_for_existence = (condition == configuration::FileExistenceState::Exists);
    const auto deadline = std::chrono::steady_clock::now() + timeout;

    if (paths.empty())
    {
        return OsalReturnType::kFail;
    }
    while (true)
    {
        bool ready = true;
        for (const auto& path : paths)
        {
            if (stop_token.stop_requested())
            {
                return OsalReturnType::kFail;
            }
            score::os::StatBuffer info{};
            const auto result = stat_os_.stat(path.c_str(), info);
            if (!result.has_value())
            {
                const auto error = result.error().GetOsDependentErrorCode();
                if (error == EINTR)
                {
                    ready = false;
                    break;
                }
                if ((error != ENOENT) && (error != ENOTDIR))
                {
                    return OsalReturnType::kFail;
                }
            }
            if (result.has_value() != wait_for_existence)
            {
                ready = false;
                break;
            }
        }
        if (ready)
        {
            return OsalReturnType::kSuccess;
        }

        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline)
        {
            return OsalReturnType::kTimeout;
        }

        // never sleep past the deadline; a stop request ends the sleep early
        const auto remaining = deadline - now;
        if (score::concurrency::wait_for(
                stop_token, std::min<std::chrono::steady_clock::duration>(poll_interval, remaining)))
        {
            return OsalReturnType::kFail;
        }
    }
}

}  // namespace score::mw::lifecycle::internal::osal
