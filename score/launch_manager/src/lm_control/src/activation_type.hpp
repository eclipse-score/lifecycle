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

#ifndef SCORE_MW_LIFECYCLE_ACTIVATION_TYPE_HPP
#define SCORE_MW_LIFECYCLE_ACTIVATION_TYPE_HPP

#include <cstdint>

namespace score::mw::lifecycle
{

/// @brief Describes how a Run Target activation request interacts with an activation that is in progress.
///
/// Passed to `ILmControl::activate_run_target()`.
enum class ActivationType : std::uint8_t
{
    /// @brief Queue the request behind any in-progress activation. It is executed afterwards.
    Queued = 0,

    /// @brief Clear the queue and cancel an in-progress activation of a different Run Target, then start this
    ///        activation immediately. A request for the Run Target that is already being activated is rejected.
    Forced = 1,
};

/// @brief Stream insertion operator for ActivationType.
///
/// Templated on the stream type so it works with any ostream-compatible stream
/// (for example, `std::ostream` or mw::log streams) without introducing
/// additional dependencies in this header.
template <typename Stream>
Stream& operator<<(Stream& os, const ActivationType activation_type)
{
    switch (activation_type)
    {
        case ActivationType::Queued:
            os << "Queued";
            return os;
        case ActivationType::Forced:
            os << "Forced";
            return os;
    }
    os << static_cast<std::uint32_t>(activation_type);
    return os;
}

}  // namespace score::mw::lifecycle

#endif  // SCORE_MW_LIFECYCLE_ACTIVATION_TYPE_HPP
