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

#include "score/mw/launch_manager/watchdog/critical_error.hpp"
#include "score/mw/launch_manager/watchdog/default/default_watchdog.hpp"
#include "score/mw/launch_manager/watchdog/watchdog_factory.hpp"

#include <gtest/gtest.h>

#include <fcntl.h>
#include <sys/mman.h>

#include <cerrno>
#include <csignal>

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
        UnmapHeartbeat(second_reader_mapping_);
        UnmapHeartbeat(reader_mapping_);
        second_watchdog_.deinit();
        watchdog_.deinit();
    }

    static void* MapHeartbeat(int descriptor)
    {
        return mmap(nullptr, sizeof(unsigned long), PROT_READ, MAP_SHARED, descriptor, 0);
    }

    static void UnmapHeartbeat(void* mapping)
    {
        if (mapping != MAP_FAILED)
        {
            EXPECT_EQ(munmap(mapping, sizeof(unsigned long)), 0);
        }
    }

    DefaultWatchdog watchdog_;
    DefaultWatchdog second_watchdog_;
    void* reader_mapping_{MAP_FAILED};
    void* second_reader_mapping_{MAP_FAILED};
};

TEST_F(DefaultWatchdogHeartbeatTest, ServiceIncrementsSharedHeartbeat)
{
    RecordProperty("Description", "serviceWatchdog() increments the heartbeat in shared memory.");

    ASSERT_TRUE(watchdog_.init());
    ASSERT_GE(watchdog_.getFd(), 0);
    reader_mapping_ = MapHeartbeat(watchdog_.getFd());
    ASSERT_NE(reader_mapping_, MAP_FAILED);

    const auto* heartbeat = static_cast<const unsigned long*>(reader_mapping_);
    EXPECT_EQ(*heartbeat, 0UL);

    for (unsigned long expected = 1; expected <= 3; ++expected)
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
    reader_mapping_ = MapHeartbeat(watchdog_.getFd());
    ASSERT_NE(reader_mapping_, MAP_FAILED);
    second_reader_mapping_ = MapHeartbeat(second_watchdog_.getFd());
    ASSERT_NE(second_reader_mapping_, MAP_FAILED);

    watchdog_.serviceWatchdog();

    EXPECT_EQ(*static_cast<const unsigned long*>(reader_mapping_), 1UL);
    EXPECT_EQ(*static_cast<const unsigned long*>(second_reader_mapping_), 0UL);
}

TEST_F(DefaultWatchdogHeartbeatTest, DeinitResetsHeartbeat)
{
    RecordProperty("Description", "deinit() followed by init() resets the heartbeat.");

    EXPECT_EQ(watchdog_.getFd(), -1);
    watchdog_.deinit();
    ASSERT_TRUE(watchdog_.init());
    const int descriptor = watchdog_.getFd();
    ASSERT_GE(descriptor, 0);
    reader_mapping_ = MapHeartbeat(descriptor);
    ASSERT_NE(reader_mapping_, MAP_FAILED);
    watchdog_.serviceWatchdog();
    EXPECT_EQ(*static_cast<const unsigned long*>(reader_mapping_), 1UL);

    watchdog_.deinit();

    const int descriptor_flags = fcntl(descriptor, F_GETFD);
    const int descriptor_error = errno;
    EXPECT_EQ(descriptor_flags, -1);
    EXPECT_EQ(descriptor_error, EBADF);
    EXPECT_EQ(watchdog_.getFd(), -1);

    ASSERT_TRUE(watchdog_.init());

    second_reader_mapping_ = MapHeartbeat(watchdog_.getFd());
    ASSERT_NE(second_reader_mapping_, MAP_FAILED);
    EXPECT_EQ(*static_cast<const unsigned long*>(second_reader_mapping_), 0UL);
}

TEST(DefaultCriticalErrorTest, OnCriticalError_Aborts)
{
    RecordProperty("Description", "The default onCriticalError() terminates the process with SIGABRT.");
    EXPECT_EXIT(onCriticalError(CriticalErrorType::kGeneralError, "test"), ::testing::KilledBySignal(SIGABRT), "");
}

}  // namespace
}  // namespace score::mw::lifecycle::watchdog
