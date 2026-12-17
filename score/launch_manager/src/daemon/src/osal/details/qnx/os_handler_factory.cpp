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

#include <memory>

#include "score/mw/launch_manager/osal/details/qnx/qnx_os_handler.hpp"
#include "score/mw/launch_manager/osal/ios_handler.hpp"
#include "score/mw/launch_manager/osal/process_termination_listener.hpp"

namespace score::mw::lifecycle::internal::osal
{

std::unique_ptr<IOsHandler> IOsHandler::create(IProcessTerminationListener& listener)
{
    return QnxOsHandler::create(listener, QnxOsHandler::OS{});
}

}  // namespace score::mw::lifecycle::internal::osal
