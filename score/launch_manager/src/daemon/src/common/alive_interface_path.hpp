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

#ifndef ALIVE_INTERFACE_PATH_HPP_INCLUDED
#define ALIVE_INTERFACE_PATH_HPP_INCLUDED

#include "score/assert.hpp"
#include "score/mw/launch_manager/common/identifier_hash.hpp"
#include <charconv>
#include <array>
#include <cstdint>
#include <limits>
#include <string>

namespace score::mw::lifecycle::internal
{

/// @brief Returns the IPC socket path for the alive monitoring interface of a component.
inline std::string aliveInterfacePath(const IdentifierHash& component_name)
{
    // digits10 is the number of digits that can be represented without change, the maximum value has one digit more
    constexpr std::size_t kMaxNumberLength = std::numeric_limits<std::uint32_t>::digits10 + 1;
    std::array<char, kMaxNumberLength> buf{};
    std::to_chars_result result = std::to_chars(buf.begin(), buf.end(), component_name.data());
    SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE(
        result.ec == std::errc(), "to_chars failed, the hash does not fit into the buffer!");

    return "/lifecycle_health_" + std::string{buf.begin(), result.ptr};
}

}  // namespace score::mw::lifecycle::internal

#endif  // ALIVE_INTERFACE_PATH_HPP_INCLUDED
