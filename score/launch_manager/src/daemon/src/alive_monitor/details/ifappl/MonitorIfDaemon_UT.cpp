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

#include <atomic>
#include <chrono>
#include <future>
#include <string>

#include "score/mw/launch_manager/alive_monitor/details/ifappl/Checkpoint.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ifappl/DataStructures.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ifappl/MonitorIfDaemon.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ifexm/ObservableEvent.hpp"

using namespace testing;

namespace score::mw::lifecycle::internal::saf
{

namespace
{

/// @brief Counter used to generate unique POSIX shared-memory names across tests.
std::atomic<int> g_ipcCounter{0};

std::string makeUniqueIpcName()
{
    // The ipc::Socket prepends '/' when the name doesn't start with it.
    return "test_monifd_ipc_" + std::to_string(g_ipcCounter.fetch_add(1));
}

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

struct MonitorIfDaemonFixture
{
    inline static const IdentifierHash kProcessId{"test_proc"};
    static constexpr std::string_view kInterfaceName = "test_interface";

    ifexm::ObservableEvent processState;
    ifappl::CheckpointIpcServer ipcServer;
    ifappl::MonitorIfDaemon monitor;
    AliveMock checkpointMock;

    MonitorIfDaemonFixture() : processState(kProcessId), ipcServer{}, monitor(ipcServer, kInterfaceName.data())
    {
        processState.attachObserver(monitor);
        monitor.attachObserver(checkpointMock);
    }

    /// @brief Initialize the IPC server so that peek/pop/hasOverflow use real shared memory.
    void initIpc()
    {
        ASSERT_TRUE(ipcServer.init(makeUniqueIpcName()) == ifappl::CheckpointIpcServer::EIpcInitResult::kOk)
            << "CheckpointIpcServer init failed";
    }

    /// @brief Send an activation event and notify observers.
    void activateProcess(std::chrono::nanoseconds ts)
    {
        processState.event.systemClockTimestamp.tv_nsec = ts.count();
        processState.event.eventType = score::mw::lifecycle::SupervisionEventType::kActivation;
        processState.pushData();
    }

    /// @brief Send a deactivation event and notify observers.
    void deactivateProcess(std::chrono::nanoseconds ts)
    {
        processState.event.systemClockTimestamp.tv_nsec = ts.count();
        processState.event.eventType = score::mw::lifecycle::SupervisionEventType::kDeactivation;
        processState.pushData();
    }

    /// @brief Write a single checkpoint element into the IPC ring buffer.
    void sendCheckpoint(std::chrono::nanoseconds ts)
    {
        ipcServer.sendEmplace(ts);
    }

    /// @brief Fill the IPC ring buffer past its capacity to set the overflow flag.
    /// @param first Timestamp of the first checkpoint, the following ones are 1ns apart. Must not be 0, which marks a
    /// data loss.
    void fillIpcBufferToTriggerOverflow(std::chrono::nanoseconds first = std::chrono::nanoseconds{1})
    {
        // Sending one element beyond capacity sets the ring-buffer overflow flag.
        for (uint32_t i = 0U; i <= ifappl::k_maxCheckpointBufferElements; ++i)
        {
            ipcServer.sendEmplace(first + std::chrono::nanoseconds{i});
        }
    }

    /// @brief Check whether the IPC ring buffer contains no checkpoint
    bool isIpcEmpty()
    {
        ifappl::CheckpointBufferElement* elem_p{nullptr};
        return ipcServer.peek(elem_p) == ifappl::CheckpointIpcServer::EIpcPeekResult::kNoDataToRead;
    }
};

}  // namespace

class MonitorIfDaemonTest : public ::testing::Test
{
  private:
    std::chrono::nanoseconds time_{};
    static constexpr std::chrono::nanoseconds kTimeStep{100U};

  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "interface-test");
        RecordProperty("DerivationTechnique", "explorative-testing");
        time_ = std::chrono::nanoseconds{0};
    }

  public:
    /// @brief Clock that increases at fixed intervals with each call
    [[nodiscard]]
    std::chrono::nanoseconds mockClock()
    {
        return time_ += kTimeStep;
    }

    /// @brief Increase the time by @c count mockClock() calls
    std::chrono::nanoseconds mockClockSkip(int count)
    {
        return time_ += (kTimeStep * count);
    }

    /// @brief Get the current time plus an offset smaller than the tick size
    [[nodiscard]]
    std::chrono::nanoseconds mockClockOffset() const
    {
        return time_ + std::chrono::nanoseconds{50U};
    }

    /// @brief Get the time @c count mockClock() calls from now
    [[nodiscard]]
    std::chrono::nanoseconds mockClockFuture(int count) const
    {
        return time_ + (kTimeStep * count);
    }
};

TEST_F(MonitorIfDaemonTest, GetInterfaceName_ReturnsNameGivenAtConstruction)
{
    RecordProperty(
        "Description", "Verify that getIdentifier() returns the hash of the string supplied to the constructor.");

    MonitorIfDaemonFixture fix;
    EXPECT_EQ(fix.monitor.getIdentifier(), IdentifierHash(MonitorIfDaemonFixture::kInterfaceName));
}

TEST_F(MonitorIfDaemonTest, InitiallyInactive_CheckForNewData_DoesNotNotifyCheckpoint)
{
    RecordProperty(
        "Description",
        "Before any supervision event the monitor is kInactive; "
        "checkForNewData must not forward any data.");

    MonitorIfDaemonFixture fix;
    EXPECT_CALL(fix.checkpointMock, updateData).Times(Exactly(0));
    fix.monitor.checkForNewData(mockClock());
}

TEST_F(MonitorIfDaemonTest, DeactivationBeforeActivation_RemainsInactive)
{
    RecordProperty(
        "Description",
        "A deactivation event before the monitor has been activated "
        "must not cause checkForNewData to read IPC data.");

    MonitorIfDaemonFixture fix;
    EXPECT_CALL(fix.checkpointMock, updateData).Times(Exactly(0));
    fix.initIpc();
    fix.deactivateProcess(mockClock());
    fix.monitor.checkForNewData(mockClock());

    fix.sendCheckpoint(mockClockOffset());
    fix.monitor.checkForNewData(mockClock());
}

TEST_F(MonitorIfDaemonTest, ActivationEvent_ActivatesMonitorOnNextCheckForNewData)
{
    RecordProperty(
        "Description",
        "An activation event must set isActivateRequest so that "
        "the next checkForNewData transitions the monitor to kActive.");

    MonitorIfDaemonFixture fix;
    fix.initIpc();
    fix.activateProcess(mockClock());
    const auto checkpoint_time = mockClockOffset();
    EXPECT_CALL(fix.checkpointMock, updateData(Field(&ifappl::Checkpoint::timestamp, checkpoint_time))).Times(1);
    fix.sendCheckpoint(checkpoint_time);
    fix.monitor.checkForNewData(mockClock());  // activates AND reads in the same call
}

TEST_F(MonitorIfDaemonTest, DeactivationEvent_DeactivatesMonitor_NoFurtherDataForwarded)
{
    RecordProperty(
        "Description",
        "After a deactivation event checkForNewData drains the IPC for the "
        "current cycle, then transitions to kInactive.  Subsequent cycles "
        "must not forward data even when the IPC buffer is non-empty.");

    MonitorIfDaemonFixture fix;
    EXPECT_CALL(fix.checkpointMock, updateData).Times(Exactly(0));
    fix.initIpc();
    fix.activateProcess(mockClock());
    fix.monitor.checkForNewData(mockClock());  // now kActive

    fix.deactivateProcess(mockClock());
    fix.monitor.checkForNewData(mockClock());  // reads remaining data, then -> kInactive

    // Data written AFTER the deactivation cycle must not reach the checkpoint.
    fix.sendCheckpoint(mockClockOffset());
    fix.monitor.checkForNewData(mockClock());  // kInactive, nothing read
}

TEST_F(MonitorIfDaemonTest, Active_CheckpointDataForwarded)
{
    RecordProperty(
        "Description",
        "When active, an IPC element whose timestamp is within the current "
        "sync window must be forwarded to the matching checkpoint observer.");

    MonitorIfDaemonFixture fix;
    fix.initIpc();
    fix.activateProcess(mockClock());
    const auto checkpoint_time = mockClock();
    EXPECT_CALL(fix.checkpointMock, updateData(Field(&ifappl::Checkpoint::timestamp, checkpoint_time))).Times(1);
    fix.sendCheckpoint(checkpoint_time);
    fix.monitor.checkForNewData(mockClock());
}

TEST_F(MonitorIfDaemonTest, Active_FutureTimestamp_NotForwardedInCurrentCycle)
{
    RecordProperty(
        "Description",
        "An IPC element whose timestamp exceeds the syncTimestamp must be "
        "left in the buffer and not forwarded during that cycle.");
    MonitorIfDaemonFixture fix;
    EXPECT_CALL(fix.checkpointMock, updateData).Times(Exactly(0));
    fix.initIpc();
    fix.activateProcess(mockClock());
    fix.sendCheckpoint(mockClockFuture(5));
    fix.monitor.checkForNewData(mockClock());  // future checkpoint not consumed
}

TEST_F(MonitorIfDaemonTest, Active_FutureTimestampCheckpoint_ConsumedInLaterCycle)
{
    RecordProperty(
        "Description",
        "An element held back because its timestamp was in the future must "
        "be consumed and forwarded when the sync window catches up.");

    MonitorIfDaemonFixture fix;
    fix.initIpc();
    fix.activateProcess(mockClock());
    const auto future_time = mockClockFuture(2);
    EXPECT_CALL(fix.checkpointMock, updateData(Field(&ifappl::Checkpoint::timestamp, future_time))).Times(1);
    fix.sendCheckpoint(future_time);
    fix.monitor.checkForNewData(mockClock());  // not consumed yet
    mockClockSkip(2);
    fix.monitor.checkForNewData(mockClock());  // now within window -> consumed
}

TEST_F(MonitorIfDaemonTest, Active_MultipleCheckpointsInOneCycle_AllForwarded)
{
    RecordProperty(
        "Description",
        "All IPC elements whose timestamps fall within the sync window must "
        "be forwarded in a single checkForNewData call.");

    MonitorIfDaemonFixture fix;
    EXPECT_CALL(fix.checkpointMock, updateData).Times(3);
    fix.initIpc();
    fix.activateProcess(mockClock());
    fix.sendCheckpoint(mockClock());
    fix.sendCheckpoint(mockClock());
    fix.sendCheckpoint(mockClock());
    fix.monitor.checkForNewData(mockClock());
}

TEST_F(MonitorIfDaemonTest, Active_OverflowDetected_ReportsDataLossAndDeactivates)
{
    RecordProperty(
        "Description",
        "When hasOverflow() is true while in kActive, the checkpoint observer is notified with a data-loss event "
        "and the monitor stops reading the IPC channel until the next activation.");

    MonitorIfDaemonFixture fix;
    EXPECT_CALL(fix.checkpointMock, updateData(kDataLoss)).Times(1);
    EXPECT_CALL(fix.checkpointMock, updateData(kRegularCheckpoint)).Times(0);
    fix.initIpc();
    fix.activateProcess(mockClock());
    fix.monitor.checkForNewData(mockClock());  // -> kActive

    fix.fillIpcBufferToTriggerOverflow();
    fix.monitor.checkForNewData(mockClock());  // overflow detected -> kInactive

    fix.sendCheckpoint(mockClockOffset());
    fix.monitor.checkForNewData(mockClock());  // not read anymore
}

TEST_F(MonitorIfDaemonTest, Active_OverflowDetected_DataLossReportedOnlyOnce)
{
    RecordProperty(
        "Description",
        "After a data loss was reported, repeated checkForNewData calls without a new activation must not push "
        "additional data loss notifications.");

    MonitorIfDaemonFixture fix;
    EXPECT_CALL(fix.checkpointMock, updateData).Times(Exactly(1));
    fix.initIpc();
    fix.activateProcess(mockClock());
    fix.monitor.checkForNewData(mockClock());
    fix.fillIpcBufferToTriggerOverflow();
    fix.monitor.checkForNewData(mockClock());  // data loss reported once
    fix.monitor.checkForNewData(mockClock());
    fix.monitor.checkForNewData(mockClock());
}

TEST_F(MonitorIfDaemonTest, Overflow_ChannelClearedForRestart_ResumesForwarding)
{
    RecordProperty(
        "Description",
        "After a data loss, the process is deactivated, the channel is cleared for the restarted process and the "
        "process is activated again. Checkpoints of the restarted process must be forwarded again.");

    MonitorIfDaemonFixture fix;
    fix.initIpc();
    fix.activateProcess(mockClock());
    fix.monitor.checkForNewData(mockClock());

    fix.fillIpcBufferToTriggerOverflow();
    EXPECT_CALL(fix.checkpointMock, updateData(kDataLoss)).Times(1);
    fix.monitor.checkForNewData(mockClock());
    Mock::VerifyAndClearExpectations(&fix.checkpointMock);

    fix.deactivateProcess(mockClock());
    fix.monitor.checkForNewData(mockClock());

    EXPECT_TRUE(fix.monitor.clearChannel());
    fix.activateProcess(mockClock());
    const auto checkpoint_time = mockClockOffset();
    fix.sendCheckpoint(checkpoint_time);
    EXPECT_CALL(fix.checkpointMock, updateData(checkpointAt(checkpoint_time))).Times(1);
    EXPECT_CALL(fix.checkpointMock, updateData(kDataLoss)).Times(0);
    fix.monitor.checkForNewData(mockClock());
}

TEST_F(MonitorIfDaemonTest, Overflow_ChannelClearedForRestartInOneCycle_ResumesForwarding)
{
    RecordProperty(
        "Description",
        "After a data loss, deactivation, clearing of the channel and activation of the restarted process happen "
        "without an alive monitor cycle in between. Checkpoints of the restarted process must be forwarded again.");

    MonitorIfDaemonFixture fix;
    fix.initIpc();
    fix.activateProcess(mockClock());
    fix.monitor.checkForNewData(mockClock());

    fix.fillIpcBufferToTriggerOverflow();
    EXPECT_CALL(fix.checkpointMock, updateData(kDataLoss)).Times(1);
    fix.monitor.checkForNewData(mockClock());
    Mock::VerifyAndClearExpectations(&fix.checkpointMock);

    fix.deactivateProcess(mockClock());
    EXPECT_TRUE(fix.monitor.clearChannel());
    fix.activateProcess(mockClock());
    const auto checkpoint_time = mockClockOffset();
    fix.sendCheckpoint(checkpoint_time);
    EXPECT_CALL(fix.checkpointMock, updateData(checkpointAt(checkpoint_time))).Times(1);
    EXPECT_CALL(fix.checkpointMock, updateData(kDataLoss)).Times(0);
    fix.monitor.checkForNewData(mockClock());
}

TEST_F(MonitorIfDaemonTest, Overflow_ActivationWithoutClearingChannel_ReportsDataLossAgain)
{
    RecordProperty(
        "Description",
        "The overflow indication is only reset by clearing the channel. An activation without clearing the channel "
        "must report the data loss again.");

    MonitorIfDaemonFixture fix;
    EXPECT_CALL(fix.checkpointMock, updateData(kDataLoss)).Times(2);
    EXPECT_CALL(fix.checkpointMock, updateData(kRegularCheckpoint)).Times(0);
    fix.initIpc();
    fix.activateProcess(mockClock());
    fix.monitor.checkForNewData(mockClock());
    fix.fillIpcBufferToTriggerOverflow();
    fix.monitor.checkForNewData(mockClock());  // first data loss

    fix.deactivateProcess(mockClock());
    fix.activateProcess(mockClock());
    fix.monitor.checkForNewData(mockClock());  // overflow is still indicated
}

TEST_F(MonitorIfDaemonTest, Active_OverflowInDeactivationCycle_NoDataLossReported)
{
    RecordProperty(
        "Description",
        "No data loss is reported in the cycle that delivers the deactivation of the process, as it is not "
        "supervised anymore. The checkpoints in the channel are still forwarded, nothing after the deactivation.");

    using std::chrono::nanoseconds;
    MonitorIfDaemonFixture fix;
    EXPECT_CALL(fix.checkpointMock, updateData(kDataLoss)).Times(0);
    EXPECT_CALL(fix.checkpointMock, updateData(kRegularCheckpoint)).Times(ifappl::k_maxCheckpointBufferElements);
    fix.initIpc();
    fix.activateProcess(nanoseconds{100});
    fix.monitor.checkForNewData(nanoseconds{200});

    fix.fillIpcBufferToTriggerOverflow(nanoseconds{300});
    fix.deactivateProcess(nanoseconds{1000});
    fix.monitor.checkForNewData(nanoseconds{2000});

    fix.sendCheckpoint(nanoseconds{2500});
    fix.monitor.checkForNewData(nanoseconds{3000});
}

TEST_F(MonitorIfDaemonTest, ActivationAndDeactivationInOneCycle_ForwardsThenDeactivates)
{
    RecordProperty(
        "Description",
        "Activation and deactivation delivered in the same cycle: the checkpoints of that cycle are forwarded, then "
        "the monitor is inactive.");

    using std::chrono::nanoseconds;
    MonitorIfDaemonFixture fix;
    EXPECT_CALL(fix.checkpointMock, updateData(checkpointAt(nanoseconds{150}))).Times(1);
    EXPECT_CALL(fix.checkpointMock, updateData(checkpointAt(nanoseconds{350}))).Times(0);
    EXPECT_CALL(fix.checkpointMock, updateData(kDataLoss)).Times(0);
    fix.initIpc();
    fix.activateProcess(nanoseconds{100});
    fix.sendCheckpoint(nanoseconds{150});
    fix.deactivateProcess(nanoseconds{200});
    fix.monitor.checkForNewData(nanoseconds{300});

    fix.sendCheckpoint(nanoseconds{350});
    fix.monitor.checkForNewData(nanoseconds{400});
}

TEST_F(MonitorIfDaemonTest, Active_DeactivationAndActivationInOneCycle_KeepsForwarding)
{
    RecordProperty(
        "Description",
        "Deactivation and activation of a restart delivered in the same cycle: the monitor stays active and keeps "
        "forwarding checkpoints.");

    using std::chrono::nanoseconds;
    MonitorIfDaemonFixture fix;
    {
        InSequence sequence;
        EXPECT_CALL(fix.checkpointMock, updateData(checkpointAt(nanoseconds{160}))).Times(1);
        EXPECT_CALL(fix.checkpointMock, updateData(checkpointAt(nanoseconds{190}))).Times(1);
        EXPECT_CALL(fix.checkpointMock, updateData(checkpointAt(nanoseconds{250}))).Times(1);
    }
    fix.initIpc();
    fix.activateProcess(nanoseconds{100});
    fix.monitor.checkForNewData(nanoseconds{150});

    fix.sendCheckpoint(nanoseconds{160});
    fix.deactivateProcess(nanoseconds{170});
    fix.activateProcess(nanoseconds{180});
    fix.sendCheckpoint(nanoseconds{190});
    fix.monitor.checkForNewData(nanoseconds{200});

    fix.sendCheckpoint(nanoseconds{250});
    fix.monitor.checkForNewData(nanoseconds{300});
}

TEST_F(MonitorIfDaemonTest, ClearChannel_RemovesCheckpointsAndOverflow)
{
    RecordProperty("Description", "clearChannel() removes all checkpoints and the overflow indication.");

    MonitorIfDaemonFixture fix;
    fix.initIpc();
    fix.fillIpcBufferToTriggerOverflow();
    ASSERT_TRUE(fix.ipcServer.hasOverflow());

    EXPECT_TRUE(fix.monitor.clearChannel());
    EXPECT_TRUE(fix.isIpcEmpty());
    EXPECT_FALSE(fix.ipcServer.hasOverflow());
}

TEST_F(MonitorIfDaemonTest, ClearChannel_WhileActive_KeepsForwarding)
{
    RecordProperty(
        "Description",
        "clearChannel() does not change the state of the monitor: checkpoints reported afterwards are forwarded, "
        "checkpoints reported before are removed.");

    MonitorIfDaemonFixture fix;
    fix.initIpc();
    fix.activateProcess(mockClock());
    fix.monitor.checkForNewData(mockClock());

    const auto removed_time = mockClock();
    fix.sendCheckpoint(removed_time);
    EXPECT_TRUE(fix.monitor.clearChannel());
    const auto forwarded_time = mockClock();
    fix.sendCheckpoint(forwarded_time);

    EXPECT_CALL(fix.checkpointMock, updateData(checkpointAt(removed_time))).Times(0);
    EXPECT_CALL(fix.checkpointMock, updateData(checkpointAt(forwarded_time))).Times(1);
    fix.monitor.checkForNewData(mockClock());
}

TEST_F(MonitorIfDaemonTest, ClearChannel_AfterDataLoss_MonitorStaysInactiveUntilActivation)
{
    RecordProperty(
        "Description",
        "Clearing the channel after a data loss does not activate the monitor; the channel is read only after the "
        "next activation.");

    MonitorIfDaemonFixture fix;
    EXPECT_CALL(fix.checkpointMock, updateData(kDataLoss)).Times(1);
    EXPECT_CALL(fix.checkpointMock, updateData(kRegularCheckpoint)).Times(0);
    fix.initIpc();
    fix.activateProcess(mockClock());
    fix.monitor.checkForNewData(mockClock());
    fix.fillIpcBufferToTriggerOverflow();
    fix.monitor.checkForNewData(mockClock());  // data loss

    EXPECT_TRUE(fix.monitor.clearChannel());
    fix.sendCheckpoint(mockClockOffset());
    fix.monitor.checkForNewData(mockClock());
}

TEST_F(MonitorIfDaemonTest, ClearChannel_WaitsUntilCheckpointsOfCycleAreForwarded)
{
    RecordProperty(
        "Description",
        "clearChannel() called by another thread while the monitor forwards the checkpoints of a cycle waits until "
        "all of them are forwarded (serialised by the channel mutex).");

    MonitorIfDaemonFixture fix;
    fix.initIpc();
    fix.activateProcess(mockClock());
    fix.monitor.checkForNewData(mockClock());

    const auto first_time = mockClock();
    const auto second_time = mockClock();
    fix.sendCheckpoint(first_time);
    fix.sendCheckpoint(second_time);

    std::future<bool> clearing;
    {
        InSequence sequence;
        EXPECT_CALL(fix.checkpointMock, updateData(checkpointAt(first_time)))
            .WillOnce([&fix, &clearing](const ifappl::Checkpoint&) {
                clearing = std::async(std::launch::async, [&fix]() {
                    return fix.monitor.clearChannel();
                });
                EXPECT_EQ(clearing.wait_for(std::chrono::milliseconds{50}), std::future_status::timeout);
            });
        EXPECT_CALL(fix.checkpointMock, updateData(checkpointAt(second_time))).Times(1);
    }
    fix.monitor.checkForNewData(mockClock());

    ASSERT_TRUE(clearing.valid());
    EXPECT_TRUE(clearing.get());
    EXPECT_TRUE(fix.isIpcEmpty());
}

}  // namespace score::mw::lifecycle::internal::saf
