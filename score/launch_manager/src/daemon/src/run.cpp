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

#include "score/mw/launch_manager/run.hpp"

#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "score/filesystem/path.h"
#include "score/mw/com/runtime.h"
#include "score/mw/com/runtime_configuration.h"
#include "score/mw/launch_manager/alive_monitor/IAliveMonitor.hpp"
#include "score/mw/launch_manager/alive_monitor/details/daemon/AliveMonitorImpl.hpp"
#include "score/mw/launch_manager/common/kernel_trace.hpp"
#include "score/mw/launch_manager/common/log.hpp"
#include "score/mw/launch_manager/configuration/component_config.hpp"
#include "score/mw/launch_manager/configuration/config.hpp"
#include "score/mw/launch_manager/configuration/flatbuffer_config_loader.hpp"
#include "score/mw/launch_manager/control/control_provider.hpp"
#include "score/mw/launch_manager/control/lazy_control_provider.hpp"
#include "score/mw/launch_manager/osal/ipc_comms.hpp"
#include "score/mw/launch_manager/process_group_manager/details/process/process_launcher.hpp"
#include "score/mw/launch_manager/process_group_manager/process_group_manager.hpp"
#include "score/mw/launch_manager/recovery_client/irecovery_client.h"
#include "score/mw/launch_manager/recovery_client/recovery_client.hpp"
#include "score/mw/launch_manager/watchdog/iwatchdog.hpp"
#include "score/mw/launch_manager/watchdog/watchdog_factory.hpp"
#include <score/expected.hpp>

namespace score::mw::lifecycle::internal
{

/// @brief Reserves a file descriptor.
/// @param fd file descriptor to reserve.
/// @warning This function aborts if fd is already open or system calls fail.
void reserveFD(int fd)
{
    // F_GETFD only succeeds on an open fd, e.g. one inherited from the parent process.
    const bool fd_already_opened = ::fcntl(fd, F_GETFD) != -1;

    if (fd_already_opened)
    {
        std::cerr << "Failed to reserve required file descriptor (" << fd << "), file descriptor already in use.";
        std::abort();
    }

    int tmp_fd;
    do
    {
        tmp_fd = open("/dev/null", O_RDWR | O_CLOEXEC);
    } while ((tmp_fd == -1) && (errno == EINTR));
    if (tmp_fd < 0)
    {
        std::cerr << "Failed to reserve required file descriptor (" << fd << "), failed to open temporary file. "
                  << std::strerror(errno);
        std::abort();
    }

    if (fd != tmp_fd)
    {
        int dup_result;
        do
        {
            dup_result = ::dup2(tmp_fd, fd);
        } while ((dup_result == -1) && (errno == EINTR));
        if (dup_result == -1)
        {
            ::close(tmp_fd);

            std::cerr << "Failed to reserve required file descriptor (" << fd
                      << "), couldn't duplicate fd with required number. " << std::strerror(errno);
            std::abort();
        }

        // F_SETFD does not block, so it cannot be interrupted by a signal; no EINTR retry is needed.
        if (::fcntl(fd, F_SETFD, FD_CLOEXEC) == -1)
        {
            ::close(tmp_fd);
            ::close(fd);

            std::cerr << "Failed to reserve required file descriptor (" << fd
                      << ") , couldn't set flags on reserved file decriptor. " << std::strerror(errno);
            std::abort();
        }

        ::close(tmp_fd);
    }
}

/// @brief Whether a State Manager is configured, i.e. whether the control service is ever needed.
bool hasStateManager(const configuration::GraphConfig& graph)
{
    return std::any_of(graph.components_.begin(), graph.components_.end(), [](const configuration::ComponentConfig& c) {
        return c.component_properties.application_profile.application_type ==
               configuration::ApplicationType::StateManager;
    });
}

/// @brief Shuts the control service down on scope exit, also when an exception unwinds the stack, so its handlers
///        never run against a destroyed process group manager.
class ControlServiceShutdownGuard
{
  public:
    explicit ControlServiceShutdownGuard(LazyControlProvider<ControlProvider>& control_service) noexcept
        : control_service_{control_service}
    {
    }
    ~ControlServiceShutdownGuard()
    {
        control_service_.shutdown();
    }

    ControlServiceShutdownGuard(const ControlServiceShutdownGuard&) = delete;
    ControlServiceShutdownGuard(ControlServiceShutdownGuard&&) = delete;
    ControlServiceShutdownGuard& operator=(const ControlServiceShutdownGuard&) = delete;
    ControlServiceShutdownGuard& operator=(ControlServiceShutdownGuard&&) = delete;

  private:
    LazyControlProvider<ControlProvider>& control_service_;
};

/// @brief Main function to start the LCM daemon.
/// This function initializes and runs the LCM daemon by creating a ProcessGroupManager,
/// initializing it, and then running it. It returns the appropriate exit code based on
/// the success or failure of the LCM daemon operation.
/// @param argc Number of command-line arguments.
/// @param argv Array of command-line arguments.
/// @return The exit code. 0 for success, non-zero for failure.
int run(int argc, const char* argv[])
{
    tracePoint("lm:run_begin");
    constexpr const char* kUsage = "Usage: launch_manager [-c <config>] [-h] [-- <watchdog options>]\n";
    std::string_view config_path{"etc/launch_manager_config.bin"};
    // Arguments after "--" are ignored and passed to the watchdog implementation instead.
    std::vector<const char*> watchdog_args{argv[0]};
    for (int i = 1; i < argc; ++i)
    {
        const std::string_view arg{argv[i]};
        if (arg == "--")
        {
            watchdog_args.insert(watchdog_args.end(), std::next(argv, i + 1), std::next(argv, argc));
            break;
        }
        if (arg == "-h")
        {
            std::cout << kUsage << "\n"
                      << "Options:\n"
                      << "  -c <config>  Path to the flatbuffer config binary.\n"
                      << "               Default: etc/launch_manager_config.bin\n"
                      << "  -h           Print this help and exit.\n"
                      << "  --           End of Launch Manager options. The following arguments are only\n"
                      << "               interpreted by the watchdog implementation.\n";
            return EXIT_SUCCESS;
        }
        if (arg == "-c")
        {
            if (i + 1 >= argc)
            {
                std::cerr << kUsage;
                return EXIT_FAILURE;
            }
            config_path = argv[++i];
        }
        else if (arg.substr(0, 2) == "-c")
        {
            config_path = arg.substr(2);
        }
        else
        {
            std::cerr << "Unknown argument: " << arg << "\n" << kUsage;
            return EXIT_FAILURE;
        }
    }
    const int watchdog_argc = static_cast<int>(watchdog_args.size());
    watchdog_args.push_back(nullptr);

    // reserve file descriptor osal::IpcCommsSync::sync_fd
    // in child processes it is replaced by dup2() in handleComms(); here it is closed before returning.
    reserveFD(osal::IpcCommsSync::sync_fd);

    int exit_code = EXIT_FAILURE;

    try
    {
        auto watchdog = watchdog::createWatchdog(watchdog_argc, watchdog_args.data());
        if (!watchdog)
        {
            LM_LOG_FATAL() << "Failed to create watchdog";
            return EXIT_FAILURE;
        }

        configuration::FlatbufferConfigLoader config_loader;
        tracePoint("lm:config_loader_start");
        auto config_result = config_loader.load(config_path);
        tracePoint("lm:config_loader_end");
        if (!config_result.has_value())
        {
            LM_LOG_FATAL() << "Failed to load config from:" << config_path;
            return EXIT_FAILURE;
        }
        LM_LOG_DEBUG() << "Launch Manager Started !!!!";

        const bool has_state_manager = hasStateManager(config_result.value().graph());
        if (has_state_manager)
        {
            // Only parses and validates the configuration, so it works before pipe, fsevmgr and /tmp_discovery
            // exist. It terminates the process if the configuration is missing or invalid.
            score::mw::com::runtime::InitializeRuntime(score::mw::com::runtime::RuntimeConfiguration{});
        }
        else
        {
            // Older configurations declared the State Manager as Reporting_And_Supervised, which no longer offers it.
            LM_LOG_INFO() << "No component has application_type State_Manager, the LmControlService is never offered";
        }

        std::shared_ptr<IRecoveryClient> recoveryClient{std::make_shared<RecoveryClient>()};

        const std::size_t supervised_components = static_cast<std::size_t>(std::count_if(
            config_result.value().graph().components_.begin(),
            config_result.value().graph().components_.end(),
            [](const configuration::ComponentConfig& component) {
                return component.component_properties.application_profile.alive_supervision.has_value();
            }));

        std::unique_ptr<saf::daemon::IAliveMonitor> healthMonitor{std::make_unique<saf::daemon::AliveMonitorImpl>(
            recoveryClient, config_result.value().takeAliveSupervision(), supervised_components)};

        // Outlives the process group manager, because the activation callback registered in its graph refers to it.
        LazyControlProvider<ControlProvider> control_service;

        auto process_group_manager = std::make_unique<ProcessGroupManager>(
            config_result.value().takeGraph(),
            std::move(healthMonitor),
            recoveryClient,
            std::move(watchdog),
            std::make_unique<osal::ProcessLauncher>(),
            has_state_manager ? &control_service : nullptr);

        // Declared after process_group_manager, so on unwind the service is shut down before the manager is destroyed.
        const ControlServiceShutdownGuard control_service_shutdown_guard{control_service};

        if (process_group_manager->initialize())
        {
            tracePoint("lm:pgm_initialized");
            if (has_state_manager)
            {
                control_service.attach(*process_group_manager);
            }
            process_group_manager->run();
            exit_code = EXIT_SUCCESS;
        }

        if (process_group_manager)
        {
            // Handlers of the offered service hold a pointer to the process group manager, so stop serving requests
            // before tearing it down. Also keeps workers that are still starting a State Manager from offering it
            // again.
            control_service.shutdown();
            process_group_manager->deinitialize();
            process_group_manager.reset();
        }
    }
    catch (...)
    {
        exit_code = EXIT_FAILURE;
    }

    close(osal::IpcCommsSync::sync_fd);

    LM_LOG_INFO() << "Launch Manager completed with exit code value:" << exit_code;

    tracePoint("lm:run_end");
    return exit_code;
}

}  // namespace score::mw::lifecycle::internal
