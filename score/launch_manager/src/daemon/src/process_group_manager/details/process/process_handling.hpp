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

#ifndef _INCLUDED_PROCESSHANDLING_
#define _INCLUDED_PROCESSHANDLING_

#include "score/mw/launch_manager/alive_monitor/isupervision_factory.hpp"
#include "score/mw/launch_manager/osal/ifile_waiter.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/iprocess.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/safe_process_map.hpp"
#include "score/mw/launch_manager/process_group_manager/icontrol_service.hpp"
#include <memory>

namespace score::mw::lifecycle::internal
{

/// @brief Collection of interfaces required to control an OS process.
struct ProcessHandling
{
    /// @brief Handle to manage the underlying posix process.
    osal::IProcess* process_interface_{nullptr};

    /// @brief Map interface used to associate launched processes with their components.
    std::shared_ptr<SafeProcessMapInserter> process_map_;

    /// @brief Interface used to wait for a FileState ready condition.
    osal::IFileWaiter* file_waiter_{nullptr};

    /// @brief Factory to construct component supervisions with.
    ISupervisionFactory& supervision_factory;

    /// @brief Service to offer before a State Manager is started. Nullptr if none is to be offered.
    IControlService* control_service{nullptr};
};

}  // namespace score::mw::lifecycle::internal

#endif
