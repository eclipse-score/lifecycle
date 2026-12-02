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

#ifndef IALIVEWORKERFACTORY_HPP_INCLUDED
#define IALIVEWORKERFACTORY_HPP_INCLUDED

#include "score/mw/launch_manager/alive_monitor/details/ifappl/DataStructures.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ifappl/MonitorIfDaemon.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ifexm/IObservableEventReader.hpp"
#include "score/mw/launch_manager/alive_monitor/details/supervision/Alive.hpp"
#include "score/mw/launch_manager/common/identifier_hash.hpp"
#include "score/mw/launch_manager/configuration/config.hpp"

#include <atomic>
#include <memory>
#include <vector>

namespace score::mw::lifecycle
{
class IRecoveryClient;
}  // namespace score::mw::lifecycle

namespace score::mw::lifecycle::internal::saf
{

// Forward declarations
namespace ifexm
{
class ObservableEvent;
}  // namespace ifexm

namespace factory
{

using ComponentAliveSupervision = configuration::ComponentAliveSupervision;

/// @brief Alive worker factory interface class
/// @details Provides methods to create worker objects
class IAliveWorkerFactory
{
  public:
    /// @brief Constructor
    IAliveWorkerFactory() = default;

    /// @brief Destructor
    virtual ~IAliveWorkerFactory() = default;

    /// @brief No Copy Constructor
    IAliveWorkerFactory(const IAliveWorkerFactory&) = delete;
    /// @brief No Copy Assignment
    IAliveWorkerFactory& operator=(const IAliveWorkerFactory&) = delete;
    /// @brief No Move Constructor
    IAliveWorkerFactory(IAliveWorkerFactory&&) = delete;
    /// @brief No Move Assignment
    IAliveWorkerFactory& operator=(IAliveWorkerFactory&&) = delete;

    /// @brief Create an Observable Event
    /// @param [out] events Container to emplace the new event into
    /// @param [in] component_id Identifier of the component we wish to monitor
    /// @param [in] f_processStateReader_r  Process state reader object for AliveMonitor
    /// @return                             Object creation successful (true), otherwise failed (false)
    virtual bool createObservableEvent(
        std::vector<ifexm::ObservableEvent>& events,
        const IdentifierHash component_id,
        ifexm::IObservableEventReader& event_reader_) = 0;

    /// @brief Create IPC for Alive Interface
    /// @param [out] servers  Container to emplace the new server into
    /// @param [in] component_id Identifier of the component we wish to Monitor
    /// @param [in] uid UID to setup the IPC channel with
    /// @return                         Object creation successful (true), otherwise failed (false)
    virtual bool createAliveIfIpc(
        std::vector<ifappl::CheckpointIpcServer>& servers,
        const IdentifierHash component_id,
        const uid_t uid) = 0;

    /// @brief Create an Alive Interface
    /// @param [out] interfaces Container to emplace the new interface into
    /// @param [in] ipc_server IPC server for the interface to use
    /// @param [in] event Event to attach observer to
    /// @param [in] permanently_failed Flag the interface sets when it fails permanently
    /// @return                             Object creation successful (true), otherwise failed (false)
    virtual bool createAliveIf(
        std::vector<ifappl::MonitorIfDaemon>& interfaces,
        ifappl::CheckpointIpcServer& ipc_server,
        ifexm::ObservableEvent& event,
        std::shared_ptr<std::atomic<bool>> permanently_failed) = 0;

    /// @brief Create alive supervision worker objects
    /// @param [out] supervisions Container to emplace the new alive supervision into
    /// @param [in] interface Interface that is part of the supervision
    /// @param [in] event Event to observe
    /// @param [in] recovery_client Recovery interface invoked when a supervision expires
    /// @param [in] component_id ID of the supervised component
    /// @param [in] component_config Supervision configuration of the component
    /// @return                             Object creation successful (true), otherwise failed (false)
    virtual bool createAliveSupervision(
        std::vector<supervision::Alive>& supervisions,
        ifappl::MonitorIfDaemon& interface,
        ifexm::ObservableEvent& event,
        const std::shared_ptr<IRecoveryClient> recovery_client,
        const IdentifierHash component_id,
        const ComponentAliveSupervision component_config) = 0;
};

}  // namespace factory
}  // namespace score::mw::lifecycle::internal::saf

#endif
