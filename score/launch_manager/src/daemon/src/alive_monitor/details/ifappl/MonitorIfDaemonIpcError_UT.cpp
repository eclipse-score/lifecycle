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

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <memory>

#include "score/mw/launch_manager/alive_monitor/details/ifappl/Checkpoint.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ifappl/DataStructures.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ifappl/MonitorIfDaemon.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ifexm/ObservableEvent.hpp"

using namespace testing;

namespace score::mw::lifecycle::internal::saf::ifappl
{
std::unique_ptr<MockCheckpointIpcServer> g_mock_checkpoint_ipc_server;
}  // namespace score::mw::lifecycle::internal::saf::ifappl

namespace score::mw::lifecycle::internal::saf
{

namespace
{

using IpcResult = ifappl::EMockIpcPeekResult;

class AliveMock : public common::Observer<ifappl::Checkpoint>
{
  public:
    MOCK_METHOD(void, updateData, (const ifappl::Checkpoint&), (noexcept));
    MOCK_METHOD(IdentifierHash, getIdentifier, (), (const, noexcept));
};

/// @brief Matches the data loss event pushed on a potential data loss of the IPC channel
const Matcher<const ifappl::Checkpoint&> kDataLoss = Field(&ifappl::Checkpoint::isDataLossEvent, true);

/// @brief Matches a checkpoint reported by the process
const Matcher<const ifappl::Checkpoint&> kRegularCheckpoint = Field(&ifappl::Checkpoint::isDataLossEvent, false);

/// @brief Matches a checkpoint reported by the process at @p timestamp
Matcher<const ifappl::Checkpoint&> checkpointAt(std::chrono::nanoseconds timestamp)
{
    return AllOf(Field(&ifappl::Checkpoint::isDataLossEvent, false), Field(&ifappl::Checkpoint::timestamp, timestamp));
}

class MonitorIfDaemonIpcErrorTest : public ::testing::Test
{
  protected:
    MonitorIfDaemonIpcErrorTest()
    {
        ifappl::g_mock_checkpoint_ipc_server = std::make_unique<NiceMock<ifappl::MockCheckpointIpcServer>>();
        // A ring that cannot be read, unless a test expects otherwise
        ON_CALL(ipcMock(), hasOverflow()).WillByDefault(Return(false));
        ON_CALL(ipcMock(), peek(_)).WillByDefault(Return(IpcResult::kIpcError));
        ON_CALL(ipcMock(), pop()).WillByDefault(Return(false));

        monitor_ = std::make_unique<ifappl::MonitorIfDaemon>(ipcServer_, "test_interface");
        processState_.attachObserver(*monitor_);
        monitor_->attachObserver(checkpointMock_);
    }

    ~MonitorIfDaemonIpcErrorTest() override
    {
        monitor_.reset();
        ifappl::g_mock_checkpoint_ipc_server.reset();
    }

    void SetUp() override
    {
        RecordProperty("TestType", "interface-test");
        RecordProperty("DerivationTechnique", "error-guessing");
    }

    static ifappl::MockCheckpointIpcServer& ipcMock()
    {
        return *ifappl::g_mock_checkpoint_ipc_server;
    }

    /// @brief Push a supervision event of @p type at @p timestamp to the monitor
    void sendEvent(SupervisionEventType type, std::chrono::nanoseconds timestamp)
    {
        processState_.event.systemClockTimestamp.tv_nsec = static_cast<long>(timestamp.count());
        processState_.event.eventType = type;
        processState_.pushData();
    }

    ifexm::ObservableEvent processState_{IdentifierHash{"test_proc"}};
    ifappl::CheckpointIpcServer ipcServer_{};
    std::unique_ptr<ifappl::MonitorIfDaemon> monitor_;
    AliveMock checkpointMock_;
};

}  // namespace

TEST_F(MonitorIfDaemonIpcErrorTest, PersistentReadFailure_ReportsDataLossOncePerActivation)
{
    RecordProperty(
        "Description",
        "If the IPC channel cannot be read, a data loss is reported once per activation, not in every cycle.");

    using std::chrono::nanoseconds;
    EXPECT_CALL(checkpointMock_, updateData(kDataLoss)).Times(2);
    EXPECT_CALL(checkpointMock_, updateData(kRegularCheckpoint)).Times(0);

    sendEvent(SupervisionEventType::kActivation, nanoseconds{100});
    monitor_->checkForNewData(nanoseconds{200});
    monitor_->checkForNewData(nanoseconds{300});

    sendEvent(SupervisionEventType::kDeactivation, nanoseconds{350});
    monitor_->checkForNewData(nanoseconds{400});

    sendEvent(SupervisionEventType::kActivation, nanoseconds{450});
    monitor_->checkForNewData(nanoseconds{500});
    monitor_->checkForNewData(nanoseconds{600});
}

TEST_F(MonitorIfDaemonIpcErrorTest, ReadFailureInDeactivationCycle_NoDataLossReported)
{
    RecordProperty(
        "Description",
        "A read failure in the cycle that delivers the deactivation is not reported as data loss, and the channel "
        "is not read anymore afterwards.");

    using std::chrono::nanoseconds;
    EXPECT_CALL(checkpointMock_, updateData).Times(0);

    EXPECT_CALL(ipcMock(), peek(_)).WillOnce(Return(IpcResult::kNoDataToRead));
    sendEvent(SupervisionEventType::kActivation, nanoseconds{100});
    monitor_->checkForNewData(nanoseconds{200});
    Mock::VerifyAndClearExpectations(&ipcMock());

    EXPECT_CALL(ipcMock(), peek(_)).WillOnce(Return(IpcResult::kIpcError));
    sendEvent(SupervisionEventType::kDeactivation, nanoseconds{250});
    monitor_->checkForNewData(nanoseconds{300});
    Mock::VerifyAndClearExpectations(&ipcMock());

    EXPECT_CALL(ipcMock(), hasOverflow()).Times(0);
    EXPECT_CALL(ipcMock(), peek(_)).Times(0);
    monitor_->checkForNewData(nanoseconds{400});
}

TEST_F(MonitorIfDaemonIpcErrorTest, ClearChannel_EmptyChannel_ResetsOverflow)
{
    RecordProperty("Description", "Clearing an empty channel succeeds and resets the overflow indication.");

    EXPECT_CALL(ipcMock(), peek(_)).WillOnce(Return(IpcResult::kNoDataToRead));
    EXPECT_CALL(ipcMock(), pop()).Times(0);
    EXPECT_CALL(ipcMock(), clearOverflow()).Times(1);

    EXPECT_TRUE(monitor_->clearChannel());
}

TEST_F(MonitorIfDaemonIpcErrorTest, ClearChannel_ResetsOverflowAfterRemovingCheckpoints)
{
    RecordProperty(
        "Description", "clearChannel() removes all checkpoints first and resets the overflow indication afterwards.");

    {
        InSequence sequence;
        EXPECT_CALL(ipcMock(), peek(_)).WillOnce(Return(IpcResult::kOk));
        EXPECT_CALL(ipcMock(), pop()).WillOnce(Return(true));
        EXPECT_CALL(ipcMock(), peek(_)).WillOnce(Return(IpcResult::kOk));
        EXPECT_CALL(ipcMock(), pop()).WillOnce(Return(true));
        EXPECT_CALL(ipcMock(), peek(_)).WillOnce(Return(IpcResult::kNoDataToRead));
        EXPECT_CALL(ipcMock(), clearOverflow()).Times(1);
    }

    EXPECT_TRUE(monitor_->clearChannel());
}

TEST_F(MonitorIfDaemonIpcErrorTest, ClearChannel_ReadFails_ReturnsFalse)
{
    RecordProperty("Description", "clearChannel() fails if the channel cannot be read.");

    EXPECT_CALL(ipcMock(), peek(_)).WillOnce(Return(IpcResult::kIpcError));
    EXPECT_CALL(ipcMock(), pop()).Times(0);
    EXPECT_CALL(ipcMock(), clearOverflow()).Times(1);

    EXPECT_FALSE(monitor_->clearChannel());
}

TEST_F(MonitorIfDaemonIpcErrorTest, ClearChannel_RemovingFails_ReturnsFalse)
{
    RecordProperty("Description", "clearChannel() fails if a checkpoint cannot be removed from the channel.");

    EXPECT_CALL(ipcMock(), peek(_)).WillOnce(Return(IpcResult::kOk));
    EXPECT_CALL(ipcMock(), pop()).WillOnce(Return(false));
    EXPECT_CALL(ipcMock(), clearOverflow()).Times(1);

    EXPECT_FALSE(monitor_->clearChannel());
}

TEST_F(MonitorIfDaemonIpcErrorTest, ClearChannel_NeverEmpty_StopsAfterMoreThanCapacity)
{
    RecordProperty(
        "Description",
        "clearChannel() ends even if the process keeps reporting checkpoints: it removes one checkpoint more than "
        "the capacity, so none from before the call is left.");

    EXPECT_CALL(ipcMock(), peek(_)).WillRepeatedly(Return(IpcResult::kOk));
    EXPECT_CALL(ipcMock(), pop()).Times(ifappl::k_maxCheckpointBufferElements + 1U).WillRepeatedly(Return(true));
    EXPECT_CALL(ipcMock(), clearOverflow()).Times(1);

    EXPECT_TRUE(monitor_->clearChannel());
}

TEST_F(MonitorIfDaemonIpcErrorTest, ChannelNeverEmpty_ReadStopsAfterMoreThanCapacityPerCycle)
{
    RecordProperty(
        "Description",
        "The read of a cycle ends even if the process keeps reporting checkpoints within the sync timestamp: at most "
        "one checkpoint more than the capacity is forwarded per cycle, the rest is read in the next cycle, and no "
        "data loss is reported.");

    using std::chrono::nanoseconds;
    constexpr std::uint32_t kReadLimit{ifappl::k_maxCheckpointBufferElements + 1U};
    ifappl::CheckpointBufferElement element{nanoseconds{150}};
    EXPECT_CALL(ipcMock(), peek(_)).WillRepeatedly(DoAll(SetArgReferee<0>(&element), Return(IpcResult::kOk)));
    EXPECT_CALL(ipcMock(), pop()).Times(2U * kReadLimit).WillRepeatedly(Return(true));
    EXPECT_CALL(checkpointMock_, updateData(kDataLoss)).Times(0);
    {
        InSequence sequence;
        EXPECT_CALL(checkpointMock_, updateData(checkpointAt(nanoseconds{150}))).Times(kReadLimit);
        EXPECT_CALL(checkpointMock_, updateData(checkpointAt(nanoseconds{250}))).Times(kReadLimit);
    }

    sendEvent(SupervisionEventType::kActivation, nanoseconds{100});
    monitor_->checkForNewData(nanoseconds{200});

    element.timestamp = nanoseconds{250};
    monitor_->checkForNewData(nanoseconds{300});
}

}  // namespace score::mw::lifecycle::internal::saf
