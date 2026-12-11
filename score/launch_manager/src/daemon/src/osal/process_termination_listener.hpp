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

#ifndef OSAL_PROCESS_TERMINATION_LISTENER_HPP_INCLUDED
#define OSAL_PROCESS_TERMINATION_LISTENER_HPP_INCLUDED

#include <cstdint>

#include "score/mw/launch_manager/osal/return_types.hpp"

namespace score::mw::lifecycle::internal::osal
{

/// @brief Receives the terminations of the child processes of the Launch Manager from the IOsHandler.
class IProcessTerminationListener
{
  public:
    virtual ~IProcessTerminationListener() = default;

    /// @brief Called on the thread of the IOsHandler after a child process terminated and was reaped.
    /// @param pid Process ID of the terminated process.
    /// @param status Termination status in the format of waitpid(). On QNX, a process that detached with
    /// procmgr_daemon() and exits normally reports the status passed to procmgr_daemon(), not its real exit status.
    virtual void onProcessTerminated(ProcessID pid, std::int32_t status) = 0;

  protected:
    IProcessTerminationListener() = default;
    IProcessTerminationListener(const IProcessTerminationListener&) = default;
    IProcessTerminationListener& operator=(const IProcessTerminationListener&) = default;
    IProcessTerminationListener(IProcessTerminationListener&&) = default;
    IProcessTerminationListener& operator=(IProcessTerminationListener&&) = default;
};

}  // namespace score::mw::lifecycle::internal::osal

#endif  // OSAL_PROCESS_TERMINATION_LISTENER_HPP_INCLUDED
