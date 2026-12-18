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

#ifndef SCORE_LCM_MOCK_CONTROL_SERVICE
#define SCORE_LCM_MOCK_CONTROL_SERVICE

#include "score/mw/launch_manager/process_group_manager/icontrol_service.hpp"
#include <gmock/gmock.h>

namespace score::mw::lifecycle::internal
{

class MockControlService : public IControlService
{
  public:
    MOCK_METHOD(score::Result<void>, ensureOffered, (), (noexcept, override));
};

}  // namespace score::mw::lifecycle::internal

#endif  // SCORE_LCM_MOCK_CONTROL_SERVICE
