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

#ifndef SCORE_LCM_ICONTROL_SERVICE
#define SCORE_LCM_ICONTROL_SERVICE

#include "score/result/result.h"

namespace score::mw::lifecycle::internal
{

/// @brief Interface to the service through which State Managers control the Launch Manager.
class IControlService
{
  public:
    virtual ~IControlService() = default;

    /// @brief Create and offer the service on the first call; later calls return the first success.
    /// @details May be called concurrently from several threads.
    [[nodiscard]] virtual score::Result<void> ensureOffered() noexcept = 0;
};

}  // namespace score::mw::lifecycle::internal

#endif  // SCORE_LCM_ICONTROL_SERVICE
