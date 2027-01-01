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

#include "score/memory/shared/i_shared_memory_resource.h"
#include "score/memory/shared/shared_memory_factory.h"
#include "score/mw/launch_manager/watchdog/critical_error.hpp"
#include "score/mw/launch_manager/watchdog/default/default_watchdog.hpp"
#include "score/mw/launch_manager/watchdog/watchdog_factory.hpp"

#include <gtest/gtest.h>

#include <fcntl.h>

#include <cerrno>
#include <csignal>
#include <memory>
#include <string>

namespace score::mw::lifecycle::watchdog
{
namespace
{

TEST(DefaultWatchdogTest, CreateWatchdogReturnsInstance)
{
    RecordProperty("Description", "createWatchdog() returns a watchdog instance.");
    EXPECT_NE(createWatchdog(0, nullptr), nullptr);
}

class DefaultWatchdogHeartbeatTest : public ::testing::Test
{
  protected:
    void TearDown() override
    {
        second_reader_resource_.reset();
        reader_resource_.reset();
        second_watchdog_.deinit();
        watchdog_.deinit();
    }

    static std::shared_ptr<ISharedMemoryResource> OpenHeartbeat(const std::string& path)
    {
        return score::memory::shared::SharedMemoryFactory::Open(path, true);
    }

    DefaultWatchdog watchdog_{"/launch_manager_watchdog_1"};
    DefaultWatchdog second_watchdog_{"/launch_manager_watchdog_2"};
    std::shared_ptr<ISharedMemoryResource> reader_resource_;
    std::shared_ptr<ISharedMemoryResource> second_reader_resource_;
};

TEST_F(DefaultWatchdogHeartbeatTest, ServiceIncrementsSharedHeartbeat)
{
    RecordProperty("Description", "serviceWatchdog() increments the heartbeat in shared memory.");

    ASSERT_TRUE(watchdog_.init());
    ASSERT_GE(watchdog_.getFd(), 0);
    reader_resource_ = OpenHeartbeat("/launch_manager_watchdog_1");
    ASSERT_NE(reader_resource_, nullptr);

    const Heartbeat* heartbeat = static_cast<const Heartbeat*>(reader_resource_->getUsableBaseAddress());
    EXPECT_EQ(*heartbeat, 0);

    for (Heartbeat expected = 1; expected <= 3; ++expected)
    {
        watchdog_.serviceWatchdog();
        EXPECT_EQ(*heartbeat, expected);
    }
}

TEST_F(DefaultWatchdogHeartbeatTest, InstancesHaveIndependentHeartbeats)
{
    RecordProperty("Description", "Servicing one watchdog does not change another watchdog.");

    ASSERT_TRUE(watchdog_.init());
    ASSERT_TRUE(second_watchdog_.init());
    EXPECT_NE(watchdog_.getFd(), second_watchdog_.getFd());
    reader_resource_ = OpenHeartbeat("/launch_manager_watchdog_1");
    ASSERT_NE(reader_resource_, nullptr);
    second_reader_resource_ = OpenHeartbeat("/launch_manager_watchdog_2");
    ASSERT_NE(second_reader_resource_, nullptr);

    watchdog_.serviceWatchdog();

    EXPECT_EQ(*static_cast<const Heartbeat*>(reader_resource_->getUsableBaseAddress()), 1);
    EXPECT_EQ(*static_cast<const Heartbeat*>(second_reader_resource_->getUsableBaseAddress()), 0);
}

TEST_F(DefaultWatchdogHeartbeatTest, DeinitResetsHeartbeat)
{
    RecordProperty("Description", "deinit() followed by init() resets the heartbeat.");

    EXPECT_EQ(watchdog_.getFd(), -1);
    watchdog_.deinit();
    ASSERT_TRUE(watchdog_.init());
    const int descriptor = watchdog_.getFd();
    ASSERT_GE(descriptor, 0);
    reader_resource_ = OpenHeartbeat("/launch_manager_watchdog_1");
    ASSERT_NE(reader_resource_, nullptr);
    watchdog_.serviceWatchdog();
    EXPECT_EQ(*static_cast<const Heartbeat*>(reader_resource_->getUsableBaseAddress()), 1);

    watchdog_.deinit();
    reader_resource_.reset();

    const int descriptor_flags = fcntl(descriptor, F_GETFD);
    const int descriptor_error = errno;
    EXPECT_EQ(descriptor_flags, -1);
    EXPECT_EQ(descriptor_error, EBADF);
    EXPECT_EQ(watchdog_.getFd(), -1);

    ASSERT_TRUE(watchdog_.init());

    second_reader_resource_ = OpenHeartbeat("/launch_manager_watchdog_1");
    ASSERT_NE(second_reader_resource_, nullptr);
    EXPECT_EQ(*static_cast<const Heartbeat*>(second_reader_resource_->getUsableBaseAddress()), 0);
}

TEST(DefaultCriticalErrorTest, OnCriticalError_Aborts)
{
    RecordProperty("Description", "The default onCriticalError() terminates the process with SIGABRT.");
    EXPECT_EXIT(onCriticalError(CriticalErrorType::kGeneralError, "test"), ::testing::KilledBySignal(SIGABRT), "");
}

}  // namespace
}  // namespace score::mw::lifecycle::watchdog
