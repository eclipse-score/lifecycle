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
#include <memory>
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

struct MonitorIfDaemonFixture
{
    inline static const IdentifierHash kProcessId{"test_proc"};
    static constexpr std::string_view kInterfaceName = "test_interface";

    ifexm::ObservableEvent processState;
    ifappl::CheckpointIpcServer ipcServer;
    std::shared_ptr<std::atomic<bool>> permanentlyFailed = std::make_shared<std::atomic<bool>>(false);
    ifappl::MonitorIfDaemon monitor;
    AliveMock checkpointMock;

    MonitorIfDaemonFixture()
        : processState(kProcessId), ipcServer{}, monitor(ipcServer, kInterfaceName.data(), permanentlyFailed)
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
    void fillIpcBufferToTriggerOverflow()
    {
        // Sending one element beyond capacity sets the ring-buffer overflow flag.
        for (uint32_t i = 0U; i <= ifappl::k_maxCheckpointBufferElements; ++i)
        {
            ipcServer.sendEmplace(static_cast<std::chrono::nanoseconds>(i));
        }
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

TEST_F(MonitorIfDaemonTest, Active_OverflowDetected_TransitionsToInactiveOverflow)
{
    RecordProperty(
        "Description",
        "When hasOverflow() is true while in kActive, handleOverflow must be "
        "called: the checkpoint observer is notified with a data-loss event "
        "and the monitor transitions to kInactiveOverflow.");

    MonitorIfDaemonFixture fix;
    EXPECT_CALL(fix.checkpointMock, updateData(Field(&ifappl::Checkpoint::isDataLossEvent, true)))
        .Times(1);  // one overflow notification
    fix.initIpc();
    fix.activateProcess(mockClock());
    fix.monitor.checkForNewData(mockClock());  // -> kActive

    fix.fillIpcBufferToTriggerOverflow();
    fix.monitor.checkForNewData(mockClock());  // overflow detected -> kInactiveOverflow
}

TEST_F(MonitorIfDaemonTest, Active_OverflowDetected_SetsPermanentlyFailedFlag)
{
    RecordProperty(
        "Description",
        "When an overflow is detected, the permanently failed flag shared with the supervision handle must be set, "
        "so that further activations of the supervision are refused.");

    MonitorIfDaemonFixture fix;
    EXPECT_CALL(fix.checkpointMock, updateData(_)).Times(AnyNumber());
    fix.initIpc();
    fix.activateProcess(mockClock());
    fix.monitor.checkForNewData(mockClock());  // -> kActive
    EXPECT_FALSE(fix.permanentlyFailed->load());

    fix.fillIpcBufferToTriggerOverflow();
    fix.monitor.checkForNewData(mockClock());  // overflow detected
    EXPECT_TRUE(fix.permanentlyFailed->load());
}

TEST_F(MonitorIfDaemonTest, Active_NoOverflow_PermanentlyFailedFlagNotSet)
{
    RecordProperty(
        "Description", "Forwarding checkpoints without an overflow must not set the permanently failed flag.");

    MonitorIfDaemonFixture fix;
    EXPECT_CALL(fix.checkpointMock, updateData(_)).Times(AnyNumber());
    fix.initIpc();
    fix.activateProcess(mockClock());
    fix.monitor.checkForNewData(mockClock());  // -> kActive
    fix.sendCheckpoint(mockClock());
    fix.monitor.checkForNewData(mockClock());
    EXPECT_FALSE(fix.permanentlyFailed->load());
}

TEST_F(MonitorIfDaemonTest, InactiveOverflow_NoProcessRestart_DoesNotRepeatNotification)
{
    RecordProperty(
        "Description",
        "While in kInactiveOverflow, repeated checkForNewData calls without "
        "a process restart must not push additional overflow notifications.");

    MonitorIfDaemonFixture fix;
    EXPECT_CALL(fix.checkpointMock, updateData).Times(Exactly(1));
    fix.initIpc();
    fix.activateProcess(mockClock());
    fix.monitor.checkForNewData(mockClock());
    fix.fillIpcBufferToTriggerOverflow();
    fix.monitor.checkForNewData(mockClock());  // -> kInactiveOverflow, mock notified once
    fix.monitor.checkForNewData(mockClock());  // still kInactiveOverflow, no restart
    fix.monitor.checkForNewData(mockClock());
}

TEST_F(MonitorIfDaemonTest, InactiveOverflow_ProcessRestarts_PushesOverflowNotificationAgain)
{
    RecordProperty(
        "Description",
        "When the supervised process restarts while the monitor is in "
        "kInactiveOverflow, the observers must be notified again so that "
        "supervisions remain aware the shared memory is still corrupted.");

    MonitorIfDaemonFixture fix;
    EXPECT_CALL(fix.checkpointMock, updateData).Times(Exactly(2));
    fix.initIpc();
    fix.activateProcess(mockClock());
    fix.monitor.checkForNewData(mockClock());
    fix.fillIpcBufferToTriggerOverflow();
    fix.monitor.checkForNewData(mockClock());  // -> kInactiveOverflow, mock notified once

    // Simulate: process goes off, then comes back.
    fix.deactivateProcess(mockClock());        // sets isDeactivateRequest
    fix.activateProcess(mockClock());          // isProcessRestarted = true
    fix.monitor.checkForNewData(mockClock());  // still kInactiveOverflow -> push again
}

TEST_F(MonitorIfDaemonTest, InactiveOverflow_ProcessRestartFlag_ClearedAfterNotification)
{
    RecordProperty(
        "Description",
        "isProcessRestarted must be cleared after the overflow notification "
        "is re-sent, so that a further checkForNewData without a new restart "
        "does not produce another notification.");

    MonitorIfDaemonFixture fix;
    EXPECT_CALL(fix.checkpointMock, updateData).Times(Exactly(2));
    fix.initIpc();
    fix.activateProcess(mockClock());
    fix.monitor.checkForNewData(mockClock());
    fix.fillIpcBufferToTriggerOverflow();
    fix.monitor.checkForNewData(mockClock());

    fix.deactivateProcess(mockClock());
    fix.activateProcess(mockClock());
    fix.monitor.checkForNewData(mockClock());  // restart handled, mock notified twice total

    fix.monitor.checkForNewData(mockClock());  // no new restart -> no additional notification
}

}  // namespace score::mw::lifecycle::internal::saf
