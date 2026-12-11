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

#ifndef MOCK_GLOBAL_RECOVERY_ACTION_HPP_INCLUDED
#define MOCK_GLOBAL_RECOVERY_ACTION_HPP_INCLUDED

#include "score/mw/launch_manager/process_group_manager/details/global_recovery_action/iglobal_recovery_action.hpp"
#include <gmock/gmock.h>

namespace score::mw::lifecycle::internal
{

class MockGlobalRecoveryAction : public IGlobalRecoveryAction
{
  public:
    MOCK_METHOD(IComponent::RequestResult, recover, (cpp::stop_token, IGraph&), (override, const));
};

}  // namespace score::mw::lifecycle::internal

#endif  // MOCK_GLOBAL_RECOVERY_ACTION_HPP_INCLUDED
