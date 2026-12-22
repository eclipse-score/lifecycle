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

// State Manager of the x86_64-qnx-lm image. It proves that LmControlService is offered to a State Manager which
// the Launch Manager starts: it connects, requests the Run Target "Running" and records every Run Target that
// is reported as active.

#include "score/result/error.h"
#include "score/result/result.h"
#include <score/mw/lifecycle/fixed_string.hpp>
#include <score/mw/lifecycle/ilm_control.hpp>
#include <score/mw/lifecycle/report_running.h>
#include <score/mw/lifecycle/run_target_activation_source.hpp>

#include <unistd.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace
{

constexpr const char* kActiveRunTargetFile = "/tmp/state_manager_active_run_target";
constexpr std::chrono::seconds kConnectionTimeout{30};

std::atomic<bool> exit_requested{false};

void signalHandler(int /*signal*/)
{
    exit_requested = true;
}

/// Replaces the content of the file at once, so that a reader never sees a partial name.
void recordActiveRunTarget(const std::string& run_target)
{
    const std::string temporary_file = std::string{kActiveRunTargetFile} + ".tmp";
    std::FILE* const file = std::fopen(temporary_file.c_str(), "w");
    if (file == nullptr)
    {
        std::perror("Failed to create the file for the active Run Target");
        return;
    }
    const bool written = std::fputs(run_target.c_str(), file) >= 0;
    const bool closed = std::fclose(file) == 0;
    if (!written || !closed || std::rename(temporary_file.c_str(), kActiveRunTargetFile) != 0)
    {
        std::perror("Failed to record the active Run Target");
    }
}

}  // namespace

int main()
{
    if (std::signal(SIGTERM, signalHandler) == SIG_ERR)
    {
        std::cerr << "Failed to register the SIGTERM handler" << std::endl;
        return EXIT_FAILURE;
    }

    score::mw::lifecycle::report_running();

    auto client_result = score::mw::lifecycle::ILmControl::Create("StateManager/LaunchManager/Instance");
    if (!client_result.has_value())
    {
        std::cerr << "Failed to create the client: " << client_result.error() << std::endl;
        return EXIT_FAILURE;
    }
    const std::unique_ptr<score::mw::lifecycle::ILmControl> client = std::move(client_result).value();

    // Registered before connecting, so that no activation is missed.
    const auto register_result = client->register_run_target_activation_callback(
        [](score::mw::lifecycle::RunTargetActivationSource, score::mw::lifecycle::RunTargetName run_target) {
            std::cout << "Run Target " << run_target << " is active" << std::endl;
            recordActiveRunTarget(std::string{run_target.as_string_view()});
        });
    if (!register_result.has_value())
    {
        std::cerr << "Failed to register the activation callback: " << register_result.error() << std::endl;
        return EXIT_FAILURE;
    }

    const auto connection_result = client->wait_for_connection(kConnectionTimeout);
    if (!connection_result.has_value())
    {
        std::cerr << "Failed to connect to the Launch Manager: " << connection_result.error().Message() << std::endl;
        return EXIT_FAILURE;
    }

    // Queued, so that it waits for the activation of the initial Run Target.
    const auto activation_result = client->activate_run_target(
        score::mw::lifecycle::RunTargetName{"Running"}, score::mw::lifecycle::ActivationType::Queued);
    if (!activation_result.has_value())
    {
        std::cerr << "Failed to request the Run Target Running: " << activation_result.error().Message() << std::endl;
        return EXIT_FAILURE;
    }

    // Polling avoids the race between checking the flag and pause().
    while (!exit_requested)
    {
        ::sleep(1);
    }

    return EXIT_SUCCESS;
}
