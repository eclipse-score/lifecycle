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

#include <unistd.h>
#include <atomic>
#include <csignal>
#include <cstdint>
#include <ctime>
#include <iostream>

#ifdef __linux__
#include <linux/prctl.h>
#include <sys/prctl.h>
#endif

#include <score/health_monitor/deadline.h>
#include <score/health_monitor/deadline_monitor.h>
#include <score/health_monitor/deadline_monitor_builder.h>
#include <score/health_monitor/health_monitor.h>
#include <score/health_monitor/health_monitor_builder.h>
#include <score/health_monitor/heartbeat_monitor.h>
#include <score/health_monitor/heartbeat_monitor_builder.h>
#include <score/health_monitor/logic_monitor.h>
#include <score/health_monitor/logic_monitor_builder.h>
#include <score/health_monitor/tag.h>
#include <score/health_monitor/time_range.h>
#include <score/mw/lifecycle/report_running.h>
#include <array>
#include <memory>
#include <string>
#include <thread>

/// @brief CLI configuration options for the demo_application process
struct Config
{
    std::uint32_t delayInMs{50};
    std::uint32_t deadlineMaxInMs{150};
    bool deadlineMaxSet{false};
    std::string configFile{};
};

std::optional<Config> parseOptions(int argc, char* const* argv) noexcept
{
    Config config{};
    int c;
    while ((c = getopt(argc, argv, "c:d:m:s:h")) != -1)
    {
        switch (static_cast<char>(c))
        {
            case 'c':
                config.configFile = optarg;
                break;

            case 'd':
                // std::cout << "Delay between reporting all checkpoints is: " << optarg << "ms" << std::endl;
                config.delayInMs = static_cast<std::uint32_t>(std::stoi(optarg));
                break;

            case 'm':
                config.deadlineMaxInMs = static_cast<std::uint32_t>(std::stoi(optarg));
                config.deadlineMaxSet = true;
                break;

            case 'h':
                std::cout << "Usage: \n\
                            -c <JSON configuration file of the health monitor. Without it, the app builds the monitors in code> \n\
                            -d <The app measures a deadline between 50ms and the maximum set with -m. You configure the delay inside this deadline measurement> \n\
                            -m <Upper bound of the deadline in ms, default 150. Raise it on targets with unpredictable CPU availability> \n";
                return std::nullopt;

            default:
                break;
        }
    }
    if (config.deadlineMaxInMs < 50U)
    {
        std::cerr << "-m must be at least 50 (the lower bound of the deadline)" << std::endl;
        return std::nullopt;
    }

    if (config.deadlineMaxSet && !config.configFile.empty())
    {
        std::cerr << "-m has no effect with -c: the file sets the ranges" << std::endl;
        return std::nullopt;
    }

    return config;
}

/// @brief Builds the health monitor in code.
/// With the default `-m`, the monitors equal those in hmon_config.json.
score::Result<std::unique_ptr<score::health_monitor::HealthMonitor>> BuildInCode(const Config& config) noexcept
{
    using namespace score::health_monitor;

    // Create returns an error if a range is not valid.
    const auto deadline_1_range =
        TimeRange::Create(std::chrono::milliseconds(50), std::chrono::milliseconds(config.deadlineMaxInMs));
    if (!deadline_1_range.has_value())
    {
        return score::MakeUnexpected<std::unique_ptr<HealthMonitor>>(deadline_1_range.error());
    }

    const auto deadline_2_range = TimeRange::Create(std::chrono::milliseconds(2), std::chrono::milliseconds(20));
    if (!deadline_2_range.has_value())
    {
        return score::MakeUnexpected<std::unique_ptr<HealthMonitor>>(deadline_2_range.error());
    }

    // The time between two heartbeats is one loop iteration, about the delay of the deadline measurement.
    const auto heartbeat_range =
        TimeRange::Create(std::chrono::milliseconds(10), std::chrono::milliseconds(config.deadlineMaxInMs + 100U));
    if (!heartbeat_range.has_value())
    {
        return score::MakeUnexpected<std::unique_ptr<HealthMonitor>>(heartbeat_range.error());
    }

    // Each loop iteration measures deadline_1 around the configured delay, sends one heartbeat, and moves the logic
    // monitor from "idle" to "measuring" and back.
    auto deadline_builder =
        DeadlineMonitorBuilder{}
            .AddDeadline(DeadlineTagView{"deadline_1"}, deadline_1_range.value())
            .AddDeadline(
                DeadlineTagView{"deadline_2"}, deadline_2_range.value());  // Not used, only shows
                                                                           // that multiple deadlines can be added

    HeartbeatMonitorBuilder heartbeat_builder{heartbeat_range.value()};

    const StateTag kIdle{"idle"};
    const StateTag kMeasuring{"measuring"};
    const std::array<StateTagView, 1> from_idle{{kMeasuring}};
    const std::array<StateTagView, 1> from_measuring{{kIdle}};
    auto logic_builder = LogicMonitorBuilder{kIdle}.AddState(kIdle, from_idle).AddState(kMeasuring, from_measuring);

    const MonitorTag kDeadlineMonitor{"deadline_monitor"};
    const MonitorTag kHeartbeatMonitor{"heartbeat_monitor"};
    const MonitorTag kLogicMonitor{"logic_monitor"};

    // The internal processing cycle is well below the heartbeat period, so no cycle sees two heartbeats.
    return HealthMonitorBuilder{}
        .AddDeadlineMonitor(kDeadlineMonitor, std::move(deadline_builder))
        .AddHeartbeatMonitor(kHeartbeatMonitor, std::move(heartbeat_builder))
        .AddLogicMonitor(kLogicMonitor, std::move(logic_builder))
        .WithInternalProcessingCycle(std::chrono::milliseconds(10))
        .WithSupervisorApiCycle(std::chrono::milliseconds(50))
        .Build();
}

std::atomic<bool> exitRequested{false};
std::atomic<bool> stopReportingCheckpoints{false};
void signalHandler(int signal)
{
    if (signal == SIGINT || signal == SIGTERM)
    {
        exitRequested = true;
    }
    else if (signal == SIGUSR1)
    {
        // std::cout << "Received SIGUSR1 signal." << std::endl;
        stopReportingCheckpoints = true;
    }
}

void set_process_name()
{
    const char* identifier = getenv("PROCESSIDENTIFIER");
    if (identifier != nullptr)
    {
#if defined(__QNXNTO__)
        if (pthread_setname_np(pthread_self(), identifier) != 0)
        {
            std::cerr << "Failed to set QNX thread name" << std::endl;
        }
#elif defined(__linux__)
        if (prctl(PR_SET_NAME, identifier) < 0)
        {
            std::cerr << "Failed to set process name to " << identifier << std::endl;
        }
#endif
    }
}

int main(int argc, char** argv)
{
    set_process_name();

    signal(SIGINT, signalHandler);
    signal(SIGTERM, signalHandler);
    signal(SIGUSR1, signalHandler);

    const auto config = parseOptions(argc, argv);
    if (!config)
    {
        return EXIT_FAILURE;
    }

    using namespace score::health_monitor;

    // The tags match those in BuildInCode() and hmon_config.json.
    const MonitorTag kDeadlineMonitor{"deadline_monitor"};
    const MonitorTag kHeartbeatMonitor{"heartbeat_monitor"};
    const MonitorTag kLogicMonitor{"logic_monitor"};
    const StateTag kIdle{"idle"};
    const StateTag kMeasuring{"measuring"};

    {
        auto hm_res =
            config->configFile.empty() ? BuildInCode(*config) : HealthMonitorBuilder::Load(config->configFile);
        if (!hm_res.has_value())
        {
            if (config->configFile.empty())
            {
                std::cerr << "Failed to build health monitor" << std::endl;
            }
            else
            {
                std::cerr << "Failed to load health monitor from " << config->configFile << std::endl;
            }

            return EXIT_FAILURE;
        }
        const auto hm = std::move(hm_res).value();

        // Every monitor must be taken before Start().
        auto deadline_monitor_res = hm->GetDeadlineMonitor(kDeadlineMonitor);
        auto heartbeat_monitor_res = hm->GetHeartbeatMonitor(kHeartbeatMonitor);
        auto logic_monitor_res = hm->GetLogicMonitor(kLogicMonitor);
        if (!deadline_monitor_res.has_value() || !heartbeat_monitor_res.has_value() || !logic_monitor_res.has_value())
        {
            std::cerr << "Failed to get the monitors" << std::endl;
            return EXIT_FAILURE;
        }
        const auto deadline_mon = std::move(deadline_monitor_res).value();
        const auto heartbeat_mon = std::move(heartbeat_monitor_res).value();
        const auto logic_mon = std::move(logic_monitor_res).value();

        auto deadline_res = deadline_mon->GetDeadline(DeadlineTagView{"deadline_1"});
        if (!deadline_res.has_value())
        {
            std::cerr << "Failed to get deadline" << std::endl;
            return EXIT_FAILURE;
        }
        const auto deadline = std::move(deadline_res).value();

        if (!hm->Start().has_value())
        {
            std::cerr << "Failed to start health monitor" << std::endl;
            return EXIT_FAILURE;
        }

        score::mw::lifecycle::report_running();

        while (!exitRequested)
        {
            if (stopReportingCheckpoints.load())
            {
                break;
            }

            // A failed transition is a supervision failure: the worker stops the alive notifications.
            static_cast<void>(logic_mon->Transition(kMeasuring));
            {
                // The handle stops the deadline when it goes out of scope.
                const auto deadline_guard = deadline->Start();
                std::this_thread::sleep_for(std::chrono::milliseconds(config->delayInMs));
            }
            static_cast<void>(logic_mon->Transition(kIdle));
            heartbeat_mon->Heartbeat();
        }
    }

    while (stopReportingCheckpoints && !exitRequested)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    return EXIT_SUCCESS;
}
