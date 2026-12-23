/********************************************************************************
 * Copyright (c) 2025 Contributors to the Eclipse Foundation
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

/// @file

#ifndef SCORE_LCM_ERROR_DOMAIN_H_
#define SCORE_LCM_ERROR_DOMAIN_H_

#include "score/result/result.h"

namespace score::mw::lifecycle
{

enum class ExecErrc : score::result::ErrorCode
{
    /// @brief Some unspecified error occurred
    kGeneralError = 1,

    /// @brief Invalid argument was passed
    kInvalidArguments = 2,

    /// @brief Communication error occurred
    kCommunicationError = 3,

    /// @brief Wrong meta model identifier passed to a function
    kMetaModelError = 4,

    /// @brief Transition to the requested Run Target was cancelled by a newer request
    kCancelled = 5,

    /// @brief Requested operation could not be performed
    kFailed = 6,

    /// @brief Unexpected termination while stopping the previous Run Target
    kFailedUnexpectedTerminationOnExit = 7,

    /// @brief Unexpected termination while starting the next Run Target
    kFailedUnexpectedTerminationOnEnter = 8,

    /// @brief Transition invalid (e.g. report kRunning when already in Running Process State)
    kInvalidTransition = 9,

    /// @brief Transition to the requested Run Target failed because it is already active
    /// @note No longer returned: a request for the active Run Target is accepted.
    kAlreadyInState = 10,

    /// @brief Transition to the requested Run Target failed because the same transition is already in progress
    /// @note No longer returned: a forced request restarts the transition to the same Run Target.
    kInTransitionToSameState = 11,

    /// @brief A Run Target activation is already in progress; no single Run Target is currently active
    kActivationInProgress = 12,

    /// @brief The activation request queue is full; the request was discarded
    kRequestQueueIsFull = 13,

    /// @brief The requested Run Target does not exist in the current configuration
    kRunTargetDoesntExist = 14,

    /// @brief The requested functionality is not yet implemented
    kNotImplemented = 15,

    /// @brief The request could not be completed because launch manager is shutting down
    kShuttingDown = 16,

    /// @brief The operation timed out
    kTimeout = 17,
};

class ExecErrorDomain final : public score::result::ErrorDomain
{

    [[nodiscard]] std::string_view MessageFor(const score::result::ErrorCode& code) const noexcept override
    {
        switch (static_cast<ExecErrc>(code))
        {
            case ExecErrc::kGeneralError:
                return "Some unspecified error occurred";
            case ExecErrc::kInvalidArguments:
                return "An invalid argument was passed";
            case ExecErrc::kCommunicationError:
                return "A communication error occurred";
            case ExecErrc::kMetaModelError:
                return "Wrong meta model identifier passed to a function";
            case ExecErrc::kCancelled:
                return "Transition to the requested Run Target was cancelled by a newer request";
            case ExecErrc::kFailed:
                return "Requested operation could not be performed";
            case ExecErrc::kFailedUnexpectedTerminationOnExit:
                return "Unexpected termination while stopping the previous Run Target";
            case ExecErrc::kFailedUnexpectedTerminationOnEnter:
                return "Unexpected termination while starting the next Run Target";
            case ExecErrc::kInvalidTransition:
                return "Transition invalid (e.g. report kRunning when already in Running Process State)";
            case ExecErrc::kAlreadyInState:
                return "Transition to the requested Run Target failed because it is already active";
            case ExecErrc::kInTransitionToSameState:
                return " Transition to the requested Run Target failed because the same transition"
                       " is already in progress";
            case ExecErrc::kActivationInProgress:
                return "A Run Target activation is already in progress; no single Run Target is currently active";
            case ExecErrc::kRequestQueueIsFull:
                return "The activation request queue is full; the request was discarded";
            case ExecErrc::kRunTargetDoesntExist:
                return "The requested Run Target does not exist in the current configuration";
            case ExecErrc::kNotImplemented:
                return "The requested functionality is not yet implemented";
            case ExecErrc::kShuttingDown:
                return "The request could not be completed because launch manager is shutting down";
            case ExecErrc::kTimeout:
                return "The operation timed out";
            default:
                return "Unknown error";
        }
    }
};

/// @brief The single ExecErrorDomain instance every ExecErrc-based Error refers to.
inline constexpr ExecErrorDomain g_ExecErrorDomain{};

constexpr score::result::Error MakeError(ExecErrc code, const std::string_view user_message = "") noexcept
{
    return score::result::Error{static_cast<score::result::ErrorCode>(code), g_ExecErrorDomain, user_message};
}

}  // namespace score::mw::lifecycle

#endif  // SCORE_LCM_ERROR_DOMAIN_H_
