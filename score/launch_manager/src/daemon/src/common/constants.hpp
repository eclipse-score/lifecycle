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

#ifndef CONSTANTS_HPP_INCLUDED
#define CONSTANTS_HPP_INCLUDED

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstddef>
#include <cstdint>

namespace score::mw::lifecycle::internal
{

/// @brief Maximum number of env variables
constexpr std::size_t kMaxEnv = 100U;

/// @brief As required by posix we need extra space in envp_ for NULL pointer
constexpr std::size_t kEnvArraySize = kMaxEnv + 1U;

/// @brief The maximum time to wait trying to add items to, or get items from, a queue
constexpr std::chrono::milliseconds kMaxQueueDelay{500};

/// @brief Timeout duration for graph operations.
constexpr std::chrono::milliseconds kGraphTimeout{10000};

/// @brief The maximum time to wait for a process termination
constexpr std::chrono::milliseconds kMaxSigKillDelay{2000};

/// @brief Default timeout for Off state transition
constexpr std::chrono::milliseconds kDefaultOffStateTransitionTimeout{3000};

/// @brief The period at which the main loop services the watchdog
constexpr std::int64_t kMainLoopCycleTimeMs{50};
constexpr std::int64_t kMainLoopCycleTimeNs{kMainLoopCycleTimeMs * 1'000'000LL};

enum class ProcessLimits : std::uint32_t
{
    /// @brief Maximum number of processes allowed
    kMaxProcesses = 1024U,

    /// @brief Size of the used thread pool
    kNumWorkerThreads = 16U,
};

/// @brief Stack size of each worker thread in the thread pool, in bytes.
/// Sanitizer builds need much more stack, so they use the platform default (a stack size hint of 0 is ignored).
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr std::size_t kWorkerThreadStackSize{0U};
#else
inline const std::size_t kWorkerThreadStackSize{
    std::max(static_cast<std::size_t>(PTHREAD_STACK_MIN), std::size_t{32UL * 1024UL})};
#endif

/// @brief Default size of Alive Supervision checkpoint buffer
/// @details Must hold a completely filled checkpoint ring buffer (k_maxCheckpointBufferElements = 512) plus the sync
/// and supervision events of one cycle, otherwise a full ring buffer causes a data loss. Checked in
/// AliveWorkerFactory.cpp.
constexpr uint16_t kDefaultAliveSupCheckpointBufferElements{512U + 16U};

/// @brief Default size of the pending activation queue
constexpr std::uint8_t kPendingActivationQueueCapacity = 10U;

}  // namespace score::mw::lifecycle::internal

#endif  // CONSTANTS_HPP_INCLUDED
