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
#include <string_view>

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
};

/// @brief Stack size of each worker thread in the thread pool, in bytes.
/// Sanitizer builds need much more stack, so they use the platform default (a stack size hint of 0 is ignored).
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr std::size_t kWorkerThreadStackSize{0U};
#else
inline const std::size_t kWorkerThreadStackSize{
    std::max(static_cast<std::size_t>(PTHREAD_STACK_MIN), std::size_t{32UL * 1024UL})};
#endif

/// @brief Maximum number of checkpoints in the shared memory ring buffer, which a supervised process reports its alive
/// indications to
constexpr std::uint16_t kMaxCheckpointsInSharedMemory{512U};

/// @brief Size of the time sorting buffer of an alive supervision, which receives the checkpoints, the sync event and
/// the supervision events of one alive monitor cycle
/// @details Holds a completely filled shared memory ring buffer plus the sync and supervision events of one cycle,
/// otherwise a full ring buffer causes a data loss.
constexpr std::uint16_t kTimeSortingBufferSize{kMaxCheckpointsInSharedMemory + 16U};

/// @brief Environment variable through which the Launch Manager passes the alive interface to a supervised process.
constexpr std::string_view kAliveInterfacePathEnvVar{"LCM_ALIVE_INTERFACE_PATH"};

/// @brief Environment variable that the Launch Manager sets to "1" for a process whose alive supervision is turned off
/// by the global switch launch_manager.alive_supervision.enabled.
/// @details Such a process gets no alive interface. With this variable, its Alive instances log a warning and ignore
/// the alive notifications, instead of failing, so the process does not need to change for the switch.
constexpr std::string_view kAliveSupervisionGloballyDisabledEnvVar{"LCM_ALIVE_SUPERVISION_GLOBALLY_DISABLED"};

/// @brief Default size of the pending activation queue
constexpr std::uint8_t kPendingActivationQueueCapacity = 10U;

}  // namespace score::mw::lifecycle::internal

#endif  // CONSTANTS_HPP_INCLUDED
