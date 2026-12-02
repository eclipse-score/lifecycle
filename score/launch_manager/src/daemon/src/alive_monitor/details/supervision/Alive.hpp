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

#ifndef ALIVE_HPP_INCLUDED
#define ALIVE_HPP_INCLUDED

#include <chrono>
#include <cstdint>
#include <memory>
#include <variant>

#include "score/mw/launch_manager/alive_monitor/details/common/Observer.hpp"
#include "score/mw/launch_manager/alive_monitor/details/common/TimeSortingBuffer.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ifappl/Checkpoint.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ifexm/ObservableEvent.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ifexm/supervision_event.hpp"
#include "score/mw/launch_manager/alive_monitor/details/supervision/ISupervision.hpp"
#include "score/mw/launch_manager/common/identifier_hash.hpp"
#include "score/mw/launch_manager/configuration/component_config.hpp"
#include "score/mw/launch_manager/recovery_client/irecovery_client.h"

namespace score::mw::lifecycle::internal::saf::supervision
{

using configuration::ComponentAliveSupervision;

/// @brief Alive Supervision
/// @details Alive Supervision contains the logic for health monitoring - Alive supervision
/// @verbatim embed:rst:leading-slashes
/// The Alive Supervision state machine implementation is a combination of Adaptive Autosar
/// Alive Supervision (correct, incorrect, debouncing) and Local Supervision requirements (de/activation).
/// The resulting state machine is documented here:
///
///     - :ref:`Alive Supervision - State Machine<supervision-state-machine-overview>`
///     - :ref:`Alive timing diagram for normal reference cycle<alive-timing-evaluation-normal-ref-cycle>`
///     - :ref:`Alive timing diagram for small reference cycle<alive-timing-evaluation-small-ref-cycle>`
///     - :ref:`Alive timing diagram for large reference cycle<alive-timing-evaluation-large-ref-cycle>`
///
/// @endverbatim
class Alive : public ISupervision,
              public saf::common::Observable<Alive>,
              public saf::common::Observer<ifappl::Checkpoint>,
              public saf::common::Observer<ifexm::ObservableEvent>
{
  public:
    /// @brief No Default Constructor
    Alive() = delete;

    /// @brief Default Move Constructor
    Alive(Alive&&) = default;
    /// @brief No Move Assignment
    Alive& operator=(Alive&&) = delete;
    /// @brief No Copy Constructor
    Alive(const Alive&) = delete;
    /// @brief No Copy Assignment
    Alive& operator=(const Alive&) = delete;

    /// @brief Constructor
    /// @param [in] id Id of the component to monitor
    /// @param [in] f_aliveCfg_r    Alive Supervision configuration structure
    /// @param [in] recovery_client Client to notify in case of a supervision failure
    /// @param [in] interface Interface for the supervision to observe
    /// @param [in] bufferSize Size of the internal buffer: the maximum number of events to evaluate the supervision can
    /// store without losing data
    /// @warning    Constructor may throw std::exceptions
    explicit Alive(
        const IdentifierHash id,
        const ComponentAliveSupervision& f_aliveCfg_r,
        const std::shared_ptr<IRecoveryClient> recovery_client,
        common::Observable<ifappl::Checkpoint>& interface,
        const uint16_t bufferSize) noexcept(false);

    /// @brief Destructor
    ~Alive() override = default;

    /// @brief Status enumeration
    enum class EStatus : uint32_t
    {
        /// @brief Supervision is active and no failure is present.
        kOk = 0U,
        /// @brief A failure was detected but still within tolerance/debouncing.
        kFailed = 1U,
        /// @brief A failure was detected and qualified.
        kExpired = 2U,
        /// @brief Supervision is not active.
        kDeactivated = 4U
    };

    /// @brief Update checkpoint data
    /// @details Checkpoints are pushed into time sorting buffer.
    /// @param [in] f_observable_r     Checkpoint object which has sent the update
    void updateData(const ifappl::Checkpoint& f_observable_r) noexcept(true) override;

    /// @brief Update data received for observable events
    /// @details Activation event or deactivation event is inserted into buffer if observable event and process group
    /// state changed.
    /// @param [in] f_observable_r     Process state object which has sent the update
    void updateData(const ifexm::ObservableEvent& f_observable_r) noexcept(true) override;

    /// @copydoc ISupervision::evaluate()
    void evaluate(const std::chrono::nanoseconds f_syncTimestamp) override;

    /// @brief Get Supervision status
    /// @return     Status of Supervision
    EStatus getStatus(void) const noexcept(true);

    /// @brief Get timestamp of supervision event
    /// @return     Timestamp of checkpoint supervision event
    std::chrono::nanoseconds getTimestamp(void) const noexcept(true);

    /// @brief Check whether a recovery request failed to enqueue (ring buffer full)
    /// @return True if sendRecoveryRequest failed
    bool hasRecoveryEnqueueFailed(void) const noexcept;

    /// @return Hashed name used to identify this object
    IdentifierHash getIdentifier() const noexcept override;

  private:
    /// @brief Time sorted checkpoint snapshot
    struct CheckpointSnapshot final
    {
        /// @brief timestamp of checkpoint
        std::chrono::nanoseconds timestamp{std::chrono::nanoseconds::max()};
    };

    /// @brief Time sorted supervision event snapshot (activation / deactivation event)
    struct SupervisionEventSnapshot final
    {
        /// @brief Timestamp of the supervision event
        std::chrono::nanoseconds timestamp{std::chrono::nanoseconds::max()};
        /// @brief Supervision event type that triggered this snapshot
        // cppcheck-suppress unusedStructMember
        score::mw::lifecycle::SupervisionEventType eventType{score::mw::lifecycle::SupervisionEventType::kDeactivation};
    };

    /// @brief Sync snapshot stores sync timestamp in the time sorting buffer
    using SyncSnapshot = std::chrono::nanoseconds;

    /// @brief Defines one element of time sorted update event
    using TimeSortedUpdateEvent = std::variant<SupervisionEventSnapshot, CheckpointSnapshot, SyncSnapshot>;

    /// @brief Enumeration of supervision update events
    enum class EUpdateEventType : std::uint8_t
    {
        /// @brief update event for no change in activation/deactivation
        kNoChange = 0U,

        /// @brief update event for activation of supervision
        kActivation = 1U,

        /// @brief update event for deactivation of supervision
        kDeactivation = 2U,

        /// @brief update event for reported checkpoint
        kCheckpoint = 3U,

        /// @brief artificial update event for evaluation of supervision (relevant for Alive only)
        kEvaluation = 4U,

        /// @brief artificial update event for synchronization (relevant for Alive only)
        kSync = 5U
    };

    /// @brief Get timestamp of current update event
    /// @param [in] f_updateEvent    Sorted update event (e.g, Activation, Deactivation, Checkpoint, ...) from Buffer
    /// @return                      Timestamp of update event
    static std::chrono::nanoseconds getTimestampOfUpdateEvent(const TimeSortedUpdateEvent f_updateEvent) noexcept(true);

    /// @brief Check and trigger transition out of state Deactivated
    /// @param [in] f_updateEventType       Type of update event (e.g, Activation, Deactivation, Checkpoint, ...)
    /// @param [in] f_updateEventTimestamp  Timestamp of update event
    void checkTransitionsOutOfDeactivated(
        const EUpdateEventType f_updateEventType,
        const std::chrono::nanoseconds f_updateEventTimestamp) noexcept(true);

    /// @brief Check and trigger common transitions to state Deactivated
    /// @param [in] f_updateEventType       Type of update event (e.g, Activation, Deactivation, Checkpoint, ...)
    /// @param [in] f_updateEventTimestamp  Timestamp of update event
    void checkTransitionsToDeactivated(
        const EUpdateEventType f_updateEventType,
        const std::chrono::nanoseconds f_updateEventTimestamp) noexcept(true);

    /// @brief Check and trigger transition out of state Ok
    /// @param [in] f_updateEventType       Type of update event (e.g, Activation, Deactivation, Checkpoint, ...)
    /// @param [in] f_updateEventTimestamp  Timestamp of update event
    void checkTransitionsOutOfOk(
        const EUpdateEventType f_updateEventType,
        const std::chrono::nanoseconds f_updateEventTimestamp) noexcept(true);

    /// @brief Check and trigger transition out of state Failed
    /// @param [in] f_updateEventType       Type of update event (e.g, Activation, Deactivation, Checkpoint, ...)
    /// @param [in] f_updateEventTimestamp  Timestamp of update event
    void checkTransitionsOutOfFailed(
        const EUpdateEventType f_updateEventType,
        const std::chrono::nanoseconds f_updateEventTimestamp) noexcept(true);

    /// @brief Get the type of current update events for alive supervision (including evaluation event)
    /// @param [in] f_isEvaluationEvent  Flag for indicating evaluation event
    /// @param [in] f_updateEvent        Sorted update event (e.g, Activation, Deactivation, Checkpoint, ...) from
    /// Buffer
    /// @return                     type of update event
    EUpdateEventType getAliveEventType(bool f_isEvaluationEvent, const TimeSortedUpdateEvent f_updateEvent) noexcept(
        true);

    /// @brief Detect evaluation event for alive supervision
    /// @details If reference cycle end is reached, evaluation event is triggered. Otherwise original event from history
    /// buffer is processed for evaluation.
    /// @param [in] f_timestampOfUpdateEvent   Timestamp of current update event
    /// @param [in] f_updateEvent   Sorted update event (e.g, Activation, Deactivation, Checkpoint, ...) from Buffer
    /// @return                     True: evaluation event is set, False: no evaluation event
    bool detectEvaluationEvent(
        const std::chrono::nanoseconds f_timestampOfUpdateEvent,
        const TimeSortedUpdateEvent f_updateEvent) const noexcept(true);

    /// @brief Evaluate alive supervision after reference cycle in Ok state
    void evaluateRefCycleOutOfOk(void) noexcept(true);

    /// @brief Evaluate alive supervision after reference cycle in Failed state
    void evaluateRefCycleOutOfFailed(void) noexcept(true);

    /// @brief Store sync event in time sorting buffer
    /// @param [in] f_syncTimestamp   synchronization timestamp
    void storeSyncEvent(const std::chrono::nanoseconds f_syncTimestamp);

    /// @brief Handle data loss reaction
    /// @param [in] f_syncTimestamp   synchronization timestamp at which the data loss is detected
    void handleDataLossReaction(const std::chrono::nanoseconds f_syncTimestamp) noexcept(true);

    /// @brief Switch to state Deactivate
    void switchToDeactivated(void) noexcept(true);

    /// @brief Switch to state Ok
    void switchToOk(void) noexcept(true);

    /// @brief Switch to state Failed
    void switchToFailed(void) noexcept(true);

    /// @brief Reasons for Alive state transitions
    enum class EReason : std::uint8_t
    {
        /// @brief Checkpoint data was lost, e.g. due to full buffer
        kDataLoss,

        /// @brief More failed cycles than the configured tolerance
        kFailedToleranceExceeded,

        /// @brief Checkpoint data was corrupted
        kDataCorruption,

        /// @brief Overflow appeared, e.g. failed cycle counter or timestamp overflowed
        kOverflow
    };

    /// @brief Reasons for Data loss
    enum class EDataLossReason : std::uint8_t
    {
        /// @brief No data loss appeared
        kNoDataLoss,

        /// @brief Time sorted buffer is full
        kBufferFull,

        /// @brief Data loss in shared memory occurred
        kSharedMemory
    };

    /// @brief Switch to state Expired
    /// @param [in] reason    Reason for switch to Expired
    void switchToExpired(EReason reason) noexcept(true);

    /// @brief Set Next Alive Supervision Cycle
    void setNextCycle(void) noexcept(true);

    /// @brief Minimum Indication Error
    /// @return     True if Minimum indication was violated otherwise false
    bool isMinError(void) const noexcept(true);

    /// @brief Maximum Indication Error
    /// @return     True if Maximum indication was violated otherwise false
    bool isMaxError(void) const noexcept(true);

    /// @brief Logs the details about the current cycle in FAILED or EXPIRED
    void logExpiredFailedStateDetails() const noexcept(true);

    /// @brief Increment indication count and check for overflow
    /// @details If overflow appears, status is set to EXPIRED
    /// @param [in] f_updateEventTimestamp  Timestamp of last update event which lead to increment of indication count
    void incIndicationCount(const std::chrono::nanoseconds f_updateEventTimestamp) noexcept(true);

    /// @brief Set reference cycle timestamps if no overflow appears
    /// @details Set reference_cycle_start_ to the provided param and reference_cycle_end_ to f_baseValue +
    /// alive_reference_cycle_. If overflow would appear status is set to EXPIRED.
    /// @param [in] f_baseValue Value to set reference reference_cycle_start_
    /// @return true on overflow and vice versa
    bool setReferenceCycleTimestamps(std::chrono::nanoseconds f_baseValue) noexcept(true);

    /// @brief Alive reference cycle in [nano seconds]
    const std::chrono::nanoseconds alive_reference_cycle_;

    /// @brief Minimum allowed alive indications
    const uint32_t min_alive_indications_;

    /// @brief Maximum allowed alive indications
    const uint64_t max_alive_indications_;

    /// @brief Disabled status for checking minimum alive indications
    const bool is_min_check_disabled_;

    /// @brief Disabled status for checking maximum alive indications
    const bool is_max_check_disabled_;

    /// @brief Failed supervision cycle tolerance (debouncing of alive failure)
    const uint32_t failed_supervision_cycles_tolerance_;

    /// @brief Recovery client invoked when supervision expires (null means recovery is disabled)
    std::shared_ptr<score::mw::lifecycle::IRecoveryClient> recovery_client_;

    /// @brief Identifier of the supervised process, sent via recovery client when supervision expires
    const score::mw::lifecycle::IdentifierHash process_identifier_;

    /// @brief Set to true when sendRecoveryRequest fails (ring buffer full)
    bool recovery_enqueue_failed_{false};

    /// @brief Data loss reason
    EDataLossReason data_loss_reason_{EDataLossReason::kNoDataLoss};

    /// @brief True if an activation event was received since the last recovery request was sent
    ///        (or since construction, if no recovery request was sent yet)
    /// @details A data loss in state Expired triggers a new recovery request only if the process was (re)activated
    ///          since the last recovery request. Otherwise the restarted process would run without alive supervision.
    bool activated_since_recovery_request_{false};

    /// @brief status of Alive supervision
    EStatus alive_status_{EStatus::kDeactivated};

    /// @brief alive reference cycle start time in [nano seconds]
    std::chrono::nanoseconds reference_cycle_start_{0U};

    /// @brief alive reference cycle end time in [nano seconds]
    std::chrono::nanoseconds reference_cycle_end_{std::chrono::nanoseconds::max()};

    /// @brief Number of indications that belong to the current alive reference cycle
    uint32_t indication_count_{0U};

    /// @brief Number of failed alive supervision cycles
    uint32_t failed_supervision_cycles_{0U};

    /// @brief Timestamp in which state change is detected in [nano seconds]
    /// @details This timestamp is updated whenever assessment is done or data loss has occurred.
    std::chrono::nanoseconds event_timestamp_{0U};

    /// @brief Sync timestamp from current evaluation [nano seconds]
    /// @details This is required for event_timestamp_ in case of data loss
    std::chrono::nanoseconds last_sync_timestamp_{0U};

    /// @brief Time sorting buffer for update events in alive supervision
    /// @details This buffer sorts all process events and checkpoint events in the same buffer.
    score::mw::lifecycle::internal::saf::common::TimeSortingBuffer<TimeSortedUpdateEvent>
        time_sorting_update_event_buffer_;
};

}  // namespace score::mw::lifecycle::internal::saf::supervision

#endif
