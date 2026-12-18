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
#ifndef RECOVERY_ACTION_CONFIG_HPP
#define RECOVERY_ACTION_CONFIG_HPP

#include <cstdint>
#include <string>
#include <variant>

namespace score::mw::lifecycle::internal::configuration
{

/// @brief Switch to another Run Target.
struct SwitchRunTargetAction
{
    std::string run_target;
};

/// @brief Restart the failed component.
struct RestartAction
{
};

/// @brief A recovery action. Every alternative must declare its scope as a `static constexpr` member `scope`.
using RecoveryAction = std::variant<SwitchRunTargetAction, RestartAction>;

}  // namespace score::mw::lifecycle::internal::configuration

#endif  // RECOVERY_ACTION_CONFIG_HPP
