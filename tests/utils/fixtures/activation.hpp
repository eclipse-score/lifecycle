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
#ifndef TESTS_UTILS_FIXTURES_ACTIVATION_FIXTURE_HPP
#define TESTS_UTILS_FIXTURES_ACTIVATION_FIXTURE_HPP

#include "tests/utils/fixtures/control_client.hpp"
#include "tests/utils/test_helper/gated_process.hpp"
#include "tests/utils/test_helper/test_helper.hpp"
#include <score/mw/launch_manager/common/constants.hpp>
#include <score/mw/lifecycle/ilm_control.hpp>
#include <functional>
#include <string>

/// @brief Fixture for tests that need run target activation queue manipulation
class ActivationFixture : public ControlClientFixture
{
  protected:
    /// @brief Wait for the specified run target to send an activation event
    /// @param[in] expected_source The expected source of the event
    /// @param[in] expected_run_target The expected run target in the event
    void WaitForActivation(
        const score::mw::lifecycle::RunTargetActivationSource& expected_source,
        const score::mw::lifecycle::RunTargetName& expected_run_target) const
    {
        wait_for_activation(
            [&expected_source, &expected_run_target](
                score::mw::lifecycle::RunTargetActivationSource source, score::mw::lifecycle::RunTargetName target) {
                EXPECT_EQ(source, expected_source);
                EXPECT_EQ(target, expected_run_target);
            });
    }

    /// @brief Capacity of the pending activation queue
    static constexpr int QueueCapacity()
    {
        return static_cast<int>(score::mw::lifecycle::internal::kPendingActivationQueueCapacity);
    }

    /// @brief Fill the activation queue to capacity
    /// @param[in] client Control client reference, used to add run targets to the queue
    /// @param[in] name_generator Returns the run target name to request for the i-th queue entry
    void FillActivationQueue(
        score::mw::lifecycle::ILmControl& client,
        const std::function<std::string(int)>& name_generator = [](int) {
            return std::string{"run_target_a"};
        }) const
    {
        for (int i = 0; i < QueueCapacity(); ++i)
        {
            const std::string name = name_generator(i);
            const score::mw::lifecycle::RunTargetName run_target{name};
            const auto result = client.activate_run_target(run_target, score::mw::lifecycle::ActivationType::Queued);
            ASSERT_TRUE(result.has_value()) << "Request " << i << ": " << result.error().Message();
        }
    }

    /// @brief Block run target activation by creating a gated process that does not report running until
    /// signalled by file creation.
    /// @param[in] client Control client reference, used to force activate a run target that starts a gated process
    /// @param[in] blocking_run_target Name of the run target to start
    /// @param[in] ready_file Partial name of the file that the gated process creates once it is started.
    void BlockRunTargetActivation(
        score::mw::lifecycle::ILmControl& client,
        const score::mw::lifecycle::RunTargetName& blocking_run_target,
        std::string_view ready_file) const
    {
        const auto result =
            client.activate_run_target(blocking_run_target, score::mw::lifecycle::ActivationType::Forced);
        ASSERT_TRUE(result.has_value()) << result.error().Message();
        ASSERT_TRUE(wait_for_activation_in_progress(client));
        ASSERT_TRUE(wait_for_file(gatedStartedPath(ready_file)));
    }

    /// @brief Force activates a run target and waits until the State Manager is notified that it is active.
    /// @param[in] client Control client reference, used to request the activation
    /// @param[in] run_target Name of the run target to activate
    void ActivateRunTargetAndWait(
        score::mw::lifecycle::ILmControl& client,
        const score::mw::lifecycle::RunTargetName& run_target) const
    {
        const auto result = client.activate_run_target(run_target, score::mw::lifecycle::ActivationType::Forced);
        ASSERT_TRUE(result.has_value()) << result.error().Message();
        WaitForActivation(score::mw::lifecycle::RunTargetActivationSource::kStateManagerRequest, run_target);
    }

    /// @brief Unblocks a gated process by creating a file
    /// @param[in] ready_file Partial name of the file that should be created.
    void UnblockRunTargetActivation(const std::string_view ready_file) const
    {
        ASSERT_TRUE(touch_file(gatedReleasePath(ready_file)));
    }

    void WaitForGatedProcessExit(std::string_view process_name)
    {
        ASSERT_TRUE(wait_for_file(gatedExitingPath(process_name)));
    }

    bool CleanAllGatedProcessFiles(std::string_view process_name)
    {
        return check_clean(
            {gatedStartedPath(process_name), gatedReleasePath(process_name), gatedExitingPath(process_name)});
    }
};

#endif  // TESTS_UTILS_FIXTURES_ACTIVATION_FIXTURE_HPP
