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

#ifndef OSAL_IOS_HANDLER_HPP_INCLUDED
#define OSAL_IOS_HANDLER_HPP_INCLUDED

#include <memory>

#include "score/mw/launch_manager/osal/process_termination_listener.hpp"

namespace score::mw::lifecycle::internal::osal
{

/// @brief The OS handler detects the termination of the child processes of the Launch Manager on its own thread,
/// reaps them and reports them to an IProcessTerminationListener.
///
/// The implementation is selected at build time for the target OS. There is only one instance during the Launch
/// Manager's lifetime.
class IOsHandler
{
  public:
    /// @brief Creates the OS handler for the target OS and starts its thread.
    /// @param listener Receives the terminations of the child processes. Must outlive the OS handler.
    /// @return The running OS handler, or nullptr if the setup failed. Process terminations would go unnoticed in
    /// this case.
    static std::unique_ptr<IOsHandler> create(IProcessTerminationListener& listener);

    /// @brief Stops and joins the thread of the OS handler.
    virtual ~IOsHandler() = default;

    IOsHandler(const IOsHandler&) = delete;
    IOsHandler& operator=(const IOsHandler&) = delete;
    IOsHandler(IOsHandler&&) = delete;
    IOsHandler& operator=(IOsHandler&&) = delete;

  protected:
    IOsHandler() = default;
};

}  // namespace score::mw::lifecycle::internal::osal

#endif  // OSAL_IOS_HANDLER_HPP_INCLUDED
