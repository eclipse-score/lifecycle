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

#include "score/mw/launch_manager/alive_monitor/details/factory/AliveWorkerFactory.hpp"

#include <sys/mman.h>  // IWYU pragma: keep
#include <exception>
#include <memory>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "score/mw/launch_manager/alive_monitor/details/common/Observer.hpp"
#include "score/mw/launch_manager/alive_monitor/details/factory/IAliveWorkerFactory.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ifappl/DataStructures.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ifappl/MonitorIfDaemon.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ifexm/IObservableEventReader.hpp"
#include "score/mw/launch_manager/alive_monitor/details/ifexm/ObservableEvent.hpp"
#include "score/mw/launch_manager/alive_monitor/details/supervision/Alive.hpp"
#include "score/mw/launch_manager/common/alive_interface_path.hpp"
#include "score/mw/launch_manager/common/constants.hpp"
#include "score/mw/launch_manager/common/identifier_hash.hpp"
#include "score/mw/launch_manager/common/log.hpp"

namespace score::mw::lifecycle::internal::saf::factory
{

// All checkpoints of a full checkpoint ring buffer are forwarded to the alive supervision within one cycle, together
// with its sync event and the supervision events of the cycle.
static_assert(
    kDefaultAliveSupCheckpointBufferElements >= (ifappl::k_maxCheckpointBufferElements + 16U),
    "Alive supervision buffer must hold a full checkpoint ring buffer plus sync and supervision events");

AliveWorkerFactory::AliveWorkerFactory() : IAliveWorkerFactory()
{
}

/// @brief Helper method to create a new observer object in place and attach it to the given observable
/// @param [in] result Container to emplace the constructed observer to
/// @param [in] observable Object the new observer should observe
/// @param [in] description Short description of the observer class for logging
/// @param [in] args Arguments to construct the observer with
/// @returns True if successful, false otherwise. When false, @p result may or may not have been emplaced to.
template <typename ObserverType, class T, typename... Args>
// codeql[cpp/number-of-parameters-per-function] False positive: Variadic template the count comes from forwarding the arguments.
bool EmplaceAndAttach(
    std::vector<ObserverType>& result,
    common::Observable<T>& observable,
    std::string_view description,
    Args&&... args) noexcept
{
    static_assert(std::is_base_of_v<common::Observer<T>, ObserverType>, "ObserverType must be an Observer of T");

    try
    {
        common::Observer<T>& res = result.emplace_back(std::forward<Args>(args)...);
        observable.attachObserver(res);
        LM_LOG_DEBUG() << "Successfully created" << description << ":" << res.getIdentifier();
        return true;
    }
    catch (const std::exception& f_exception_r)
    {
        LM_LOG_ERROR() << "Could not emplace" << description
                       << "due to exception:" << std::string_view{f_exception_r.what()};
        return false;
    }
}

bool AliveWorkerFactory::createObservableEvent(
    std::vector<ifexm::ObservableEvent>& events,
    const IdentifierHash component_id,
    ifexm::IObservableEventReader& event_reader_)
{
    try
    {
        auto& res = events.emplace_back(component_id);
        if (event_reader_.registerObservableEvent(res, component_id))
        {
            LM_LOG_DEBUG() << "Successfully created Observable Event:" << component_id;
            return true;
        }
    }
    catch (const std::exception& f_exception_r)
    {
        LM_LOG_ERROR() << "Could not create Observable Events due to exception:"
                       << std::string_view{f_exception_r.what()};
    }

    return false;
}

bool AliveWorkerFactory::initIpcServerWithUidBasedAccess(
    ifappl::CheckpointIpcServer& f_ipcServer_r,
    const std::string& f_ipcPath_r,
    const std::int32_t f_uid) noexcept(false)
{
    constexpr mode_t kOwnerReadWrite{384U};  // 0600 in octal
    if (f_ipcServer_r.init(f_ipcPath_r, kOwnerReadWrite) != ifappl::CheckpointIpcServer::EIpcInitResult::kOk)
    {
        return false;
    }

    const uid_t uid = static_cast<uid_t>(f_uid);
    if (!f_ipcServer_r.setAccessRights(uid))
    {
        LM_LOG_ERROR() << "Could not set ACL permissions (r/w for uid" << uid
                       << ") for Monitor interface IPC with path:" << f_ipcPath_r;
        return false;
    }
    return true;
}

bool AliveWorkerFactory::createAliveIfIpc(
    std::vector<ifappl::CheckpointIpcServer>& servers,
    const IdentifierHash component_id,
    const uid_t uid)
{
    try
    {
        const std::string pathInterface = aliveInterfacePath(component_id);

        ifappl::CheckpointIpcServer server{};
        const bool initialized = initIpcServerWithUidBasedAccess(server, pathInterface, uid);
        servers.emplace_back(std::move(server));

        if (initialized)
        {
            LM_LOG_DEBUG() << "Successfully created Monitor interface IPC with path:" << pathInterface;
            return true;
        }
        else
        {
            LM_LOG_ERROR() << "Could not create Monitor interface IPC with path:" << pathInterface;
            return false;
        }
    }
    catch (const std::exception& f_exception_r)
    {
        LM_LOG_ERROR() << "Could not create Monitor interface IPC due to exception:"
                       << std::string_view{f_exception_r.what()};
        return false;
    }
}

bool AliveWorkerFactory::createAliveIf(
    std::vector<ifappl::MonitorIfDaemon>& interfaces,
    ifappl::CheckpointIpcServer& ipc_server,
    ifexm::ObservableEvent& event)
{
    return EmplaceAndAttach(interfaces, event, "MonitorInterface", ipc_server, ipc_server.getPath().data());
}

// codeql[cpp/number-of-parameters-per-function] Dismiss: A struct wouldn't make it easier to read.
bool AliveWorkerFactory::createAliveSupervision(
    std::vector<supervision::Alive>& supervisions,
    ifappl::MonitorIfDaemon& interface,
    ifexm::ObservableEvent& event,
    const std::shared_ptr<IRecoveryClient> recovery_client,
    const IdentifierHash component_id,
    const ComponentAliveSupervision component_config)
{
    return EmplaceAndAttach(
        supervisions,
        event,
        "alive supervision worker object",
        component_id,
        component_config,
        recovery_client,
        interface,
        kDefaultAliveSupCheckpointBufferElements);
}

}  // namespace score::mw::lifecycle::internal::saf::factory
