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
#ifndef SCORE_TESTS_INTEGRATION_WATCHDOG_COMMON_HEARTBEAT_HPP
#define SCORE_TESTS_INTEGRATION_WATCHDOG_COMMON_HEARTBEAT_HPP

#include "score/memory/shared/i_shared_memory_resource.h"
#include "score/memory/shared/shared_memory_factory.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <thread>
#include <type_traits>

namespace score::mw::lifecycle::test
{

// Reads the heartbeat of the default Launch Manager watchdog the way an integrator does today.
//
// There is no public Launch Manager target for the heartbeat yet (see the Watchdog section of the
// integration documentation), so the region name and the layout are copied from default_watchdog.hpp.
// They must be kept in sync with it.

/// @brief Name of the shared memory region with the Launch Manager heartbeat (kHeartbeatShmPath).
constexpr const char* kHeartbeatShmPath{"/launch_manager_heartbeat"};

/// @brief Layout of the Launch Manager heartbeat.
struct Heartbeat
{
    std::atomic<std::uint64_t> counter{0U};
};

static_assert(std::atomic<std::uint64_t>::is_always_lock_free, "The heartbeat counter must be lock-free.");
static_assert(std::is_standard_layout_v<Heartbeat>, "The heartbeat must have a stable layout.");

/// @brief Read-only view of the Launch Manager heartbeat.
/// @details The region is created with score::memory::shared, which places its own control block at the start of the
/// region. The heartbeat is located at getUsableBaseAddress(), not at offset 0, so the region must be opened with
/// score::memory::shared and cannot simply be mapped with shm_open()/mmap().
class HeartbeatReader
{
  public:
    /// @brief Opens the heartbeat region, retrying until it exists or `timeout` expires.
    /// @return The reader, or nullptr if the region could not be opened.
    static std::unique_ptr<HeartbeatReader> open(std::chrono::milliseconds timeout = std::chrono::seconds{3})
    {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (true)
        {
            auto resource = score::memory::shared::SharedMemoryFactory::Open(kHeartbeatShmPath, false);
            if (resource != nullptr)
            {
                return std::unique_ptr<HeartbeatReader>{new HeartbeatReader{std::move(resource)}};
            }
            if (std::chrono::steady_clock::now() >= deadline)
            {
                return nullptr;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{10});
        }
    }

    /// @brief Current value of the heartbeat counter.
    std::uint64_t read() const noexcept
    {
        return heartbeat_->counter.load(std::memory_order_relaxed);
    }

  private:
    explicit HeartbeatReader(std::shared_ptr<score::memory::shared::ISharedMemoryResource> resource) noexcept
        : resource_{std::move(resource)}, heartbeat_{static_cast<const Heartbeat*>(resource_->getUsableBaseAddress())}
    {
    }

    std::shared_ptr<score::memory::shared::ISharedMemoryResource> resource_;
    const Heartbeat* heartbeat_;
};

}  // namespace score::mw::lifecycle::test

#endif  // SCORE_TESTS_INTEGRATION_WATCHDOG_COMMON_HEARTBEAT_HPP
