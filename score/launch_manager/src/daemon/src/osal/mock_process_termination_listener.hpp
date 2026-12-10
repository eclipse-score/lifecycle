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

#ifndef OSAL_MOCK_PROCESS_TERMINATION_LISTENER_HPP_INCLUDED
#define OSAL_MOCK_PROCESS_TERMINATION_LISTENER_HPP_INCLUDED

#include <gmock/gmock.h>

#include "score/mw/launch_manager/osal/process_termination_listener.hpp"

namespace score::mw::lifecycle::internal::osal
{

class MockProcessTerminationListener : public IProcessTerminationListener
{
  public:
    MOCK_METHOD(void, onProcessTerminated, (ProcessID pid, std::int32_t status), (override));
};

}  // namespace score::mw::lifecycle::internal::osal

#endif  // OSAL_MOCK_PROCESS_TERMINATION_LISTENER_HPP_INCLUDED
