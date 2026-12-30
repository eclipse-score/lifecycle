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

#ifndef DATASTRUCTURES_HPP_INCLUDED
#define DATASTRUCTURES_HPP_INCLUDED

#include <cstddef>
#include <cstdint>

#include "score/mw/launch_manager/alive_monitor/details/ipc/IpcServer.hpp"
#include "score/mw/launch_manager/alive_monitor/details/timers/Timers_OsClock.hpp"
#include "score/mw/launch_manager/common/constants.hpp"

namespace score::mw::lifecycle::internal::saf::ifappl
{

/// @brief Variable data exchange buffer: For every report of checkpoint,
/// one new instance of the below structure is created and stored
/// in the shared memory
struct CheckpointBufferElement final
{
    /// @brief Timestamp of the checkpoint
    std::chrono::nanoseconds timestamp{0U};

    /// @brief Default constructor needed for storage in vector
    CheckpointBufferElement() = default;

    /// @brief Constructor for usage with emplace
    /// @param [in] f_timestamp The checkpoint timestamp
    CheckpointBufferElement(std::chrono::nanoseconds f_timestamp) noexcept(true) : timestamp(f_timestamp)
    {
    }
};

/// @brief IPC server type instantiation with maximum checkpoint buffer size
using CheckpointIpcServer = ipc::IpcServer<CheckpointBufferElement, kMaxCheckpointsInSharedMemory>;

/// @brief Size of a memory page, which the checkpoint shared memory shall fit into
constexpr std::size_t kSharedMemoryPageSize{4096U};

static_assert(
    sizeof(ipc::RingBuffer<kMaxCheckpointsInSharedMemory, sizeof(CheckpointBufferElement)>) <= kSharedMemoryPageSize,
    "Checkpoint shared memory must fit into a single memory page");

}  // namespace score::mw::lifecycle::internal::saf::ifappl

#endif
