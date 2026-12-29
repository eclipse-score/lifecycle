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
#include "score/launch_manager/src/daemon/src/configuration/details/lm_flatcfg_generated.h"
#include "score/mw/launch_manager/configuration/flatbuffer_config_loader.hpp"

#include "score/filesystem/path.h"
#include "score/mw/launch_manager/common/constants.hpp"
#include "score/os/errno.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <sys/resource.h>
#include <cerrno>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace score::mw::lifecycle::internal::configuration
{
namespace
{

namespace fb = score::mw::lifecycle::internal::configuration::fb;

using ::testing::Eq;
using ::testing::FieldsAre;
using ::testing::IsFalse;
using ::testing::IsNull;
using ::testing::IsTrue;
using ::testing::StrEq;
using ::testing::VariantWith;

const score::filesystem::Path kTestPath{"/tmp/test_config.bin"};

/// @brief Name of the Run Target the loader appends when the configuration does not provide it.
constexpr const char* kOffRunTargetName = "Off";

std::vector<uint8_t> finishBuffer(
    ::flatbuffers::FlatBufferBuilder& fbb,
    ::flatbuffers::Offset<fb::LaunchManagerConfig> root)
{
    fb::FinishLaunchManagerConfigBuffer(fbb, root);
    const auto* buf = fbb.GetBufferPointer();
    return {buf, buf + fbb.GetSize()};
}

// ============================================================================
// Helper functions to reduce test boilerplate
// ============================================================================

::flatbuffers::Offset<fb::Sandbox> buildDefaultSandbox(::flatbuffers::FlatBufferBuilder& fbb)
{
    return fb::CreateSandbox(
        fbb,
        0 /*uid*/,
        0 /*gid*/,
        0 /*supplementary_group_ids*/,
        0 /*security_policy*/,
        fb::SchedulingPolicy::OTHER,
        0 /*scheduling_priority*/);
}

::flatbuffers::Offset<fb::ComponentProperties> buildDefaultComponentProperties(::flatbuffers::FlatBufferBuilder& fbb)
{
    auto bin_name = fbb.CreateString("default_bin");
    auto ready_cond = fb::CreateReadyCondition(fbb, fb::CreateProcessStarted(fbb));
    return fb::CreateComponentProperties(fbb, bin_name, 0 /*depends_on*/, 0 /*process_arguments*/, ready_cond);
}

::flatbuffers::Offset<fb::DeploymentConfig> buildDefaultDeploymentConfig(::flatbuffers::FlatBufferBuilder& fbb)
{
    auto bin_dir = fbb.CreateString("/opt");
    auto work_dir = fbb.CreateString("/tmp");
    auto sandbox = buildDefaultSandbox(fbb);
    return fb::CreateDeploymentConfig(
        fbb,
        1000 /*ready_timeout_ms*/,
        1000 /*shutdown_timeout_ms*/,
        0 /*environmental_variables*/,
        bin_dir,
        work_dir,
        1 /*activation_attempts*/,
        0 /*activation_retry_delay_ms*/,
        0 /*recovery_action*/,
        sandbox);
}

::flatbuffers::Offset<fb::Component> buildDefaultComponent(
    ::flatbuffers::FlatBufferBuilder& fbb,
    const char* name,
    ::flatbuffers::Offset<fb::ComponentProperties> comp_props = 0,
    ::flatbuffers::Offset<fb::DeploymentConfig> deploy = 0)
{
    if (comp_props.IsNull())
    {
        comp_props = buildDefaultComponentProperties(fbb);
    }
    if (deploy.IsNull())
    {
        deploy = buildDefaultDeploymentConfig(fbb);
    }
    auto comp_name = fbb.CreateString(name);
    return fb::CreateComponent(fbb, comp_name, comp_props, deploy);
}

/// @brief Whether @p process has the environment variable @p key with the value @p value.
bool hasEnvironmentalVariable(const ProcessConfig& process, const std::string_view key, const std::string_view value)
{
    for (const auto& variable : process.environmental_variables)
    {
        if ((variable.key() == key) && (variable.value() == value))
        {
            return true;
        }
    }
    return false;
}

std::vector<uint8_t> buildConfigWithComponents(
    ::flatbuffers::FlatBufferBuilder& fbb,
    ::flatbuffers::Offset<::flatbuffers::Vector<::flatbuffers::Offset<fb::Component>>> comps,
    const bool alive_supervision_enabled = true)
{
    auto fallback = fb::CreateFallbackRunTarget(fbb, 0 /*depends_on*/, 1000 /*transition_timeout_ms*/);
    auto alive_sup = fb::CreateAliveSupervision(fbb, 1000 /*evaluation_cycle_ms*/, alive_supervision_enabled);
    auto rts = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::RunTarget>>{});
    auto irt = fbb.CreateString("Startup");
    auto config = fb::CreateLaunchManagerConfig(
        fbb,
        FlatbufferConfigLoader::kExpectedSchemaVersion,
        comps,
        rts,
        irt,
        fallback,
        alive_sup,
        16U /*worker_threads*/);
    return finishBuffer(fbb, config);
}

std::vector<uint8_t> buildConfigWithRunTargets(
    ::flatbuffers::FlatBufferBuilder& fbb,
    ::flatbuffers::Offset<::flatbuffers::Vector<::flatbuffers::Offset<fb::RunTarget>>> rts)
{
    auto fallback = fb::CreateFallbackRunTarget(fbb, 0 /*depends_on*/, 1000 /*transition_timeout_ms*/);
    auto alive_sup = fb::CreateAliveSupervision(fbb, 1000 /*evaluation_cycle_ms*/);
    auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{});
    auto irt = fbb.CreateString("Startup");
    auto config = fb::CreateLaunchManagerConfig(
        fbb,
        FlatbufferConfigLoader::kExpectedSchemaVersion,
        comps,
        rts,
        irt,
        fallback,
        alive_sup,
        16U /*worker_threads*/);
    return finishBuffer(fbb, config);
}

// ============================================================================

struct MockBufferLoader
{
    static score::os::Result<std::vector<uint8_t>> load(const score::filesystem::Path&)
    {
        return result_;
    }
    static score::os::Result<std::vector<uint8_t>> result_;
};

score::os::Result<std::vector<uint8_t>> MockBufferLoader::result_{std::vector<uint8_t>{}};

class FlatbufferConfigLoaderTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "interface-test");
        RecordProperty("DerivationTechnique", "explorative-testing");
        MockBufferLoader::result_ = std::vector<uint8_t>{};
    }

    std::vector<uint8_t> buildMinimalConfig(
        int32_t schema_version = FlatbufferConfigLoader::kExpectedSchemaVersion,
        const char* initial_run_target = "Startup")
    {
        ::flatbuffers::FlatBufferBuilder fbb;
        auto irt = fbb.CreateString(initial_run_target);
        auto fallback = fb::CreateFallbackRunTarget(fbb, 0 /*depends_on*/, 1000 /*transition_timeout_ms*/);
        auto alive_sup = fb::CreateAliveSupervision(fbb, 1000 /*evaluation_cycle_ms*/);
        auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{});
        auto rts = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::RunTarget>>{});
        auto config = fb::CreateLaunchManagerConfig(
            fbb, schema_version, comps, rts, irt, fallback, alive_sup, 16U /*worker_threads*/);
        return finishBuffer(fbb, config);
    }

    score::cpp::expected<Config, IConfigLoader::Error> loadBuffer(const std::vector<uint8_t>& buffer)
    {
        MockBufferLoader::result_ = buffer;
        return loader_.load(kTestPath);
    }

    FlatbufferConfigLoaderImpl<MockBufferLoader> loader_;
};

// ============================================================================
// Happy path tests
// ============================================================================

TEST_F(FlatbufferConfigLoaderTest, LoadMinimalConfig)
{
    RecordProperty("Description", "Loads a minimal config with only required fields.");

    auto result = loadBuffer(buildMinimalConfig(FlatbufferConfigLoader::kExpectedSchemaVersion, "Startup"));

    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->graph().initial_run_target_, Eq("Startup"));
    EXPECT_THAT(result->graph().components_.empty(), IsTrue());
    EXPECT_THAT(result->graph().run_targets_.empty(), IsTrue());
}

TEST_F(FlatbufferConfigLoaderTest, LoadSingleComponent)
{
    RecordProperty("Description", "Loads a config with one fully-populated component.");

    ::flatbuffers::FlatBufferBuilder fbb;

    auto alive_sup = fb::CreateComponentAliveSupervision(
        fbb, 500 /*reporting_cycle_ms*/, 2 /*failed_cycles_tolerance*/, 1 /*min_indications*/, 3 /*max_indications*/);
    auto bin_name = fbb.CreateString("my_binary");
    auto dep = fbb.CreateString("other_comp");
    auto deps_vec = fbb.CreateVector(std::vector<::flatbuffers::Offset<::flatbuffers::String>>{dep});
    auto arg = fbb.CreateString("--verbose");
    auto args_vec = fbb.CreateVector(std::vector<::flatbuffers::Offset<::flatbuffers::String>>{arg});
    auto ready_cond = fb::CreateReadyCondition(fbb, 0 /*process_started*/, fb::CreateRunningReported(fbb));
    auto comp_props = fb::CreateComponentProperties(fbb, bin_name, deps_vec, args_vec, ready_cond, alive_sup);

    auto bin_dir = fbb.CreateString("/opt/bin");
    auto work_dir = fbb.CreateString("/tmp");
    auto sandbox = buildDefaultSandbox(fbb);
    auto deploy = fb::CreateDeploymentConfig(
        fbb,
        1500 /*ready_timeout_ms*/,
        2500 /*shutdown_timeout_ms*/,
        0 /*environmental_variables*/,
        bin_dir,
        work_dir,
        1 /*activation_attempts*/,
        0 /*activation_retry_delay_ms*/,
        0 /*recovery_action*/,
        sandbox);

    auto comp_name = fbb.CreateString("TestComponent");
    auto component = fb::CreateComponent(fbb, comp_name, comp_props, deploy);
    auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{component});

    auto result = loadBuffer(buildConfigWithComponents(fbb, comps));

    ASSERT_THAT(result.has_value(), IsTrue());
    ASSERT_THAT(result->graph().components_.size(), Eq(1U));

    const auto& comp = result->graph().components_[0];
    EXPECT_THAT(comp.name, Eq("TestComponent"));
    EXPECT_THAT(comp.component_properties.ready_condition, VariantWith<RunningReported>(::testing::_));
    EXPECT_THAT(comp.component_properties.role.has_value(), IsFalse());
    ASSERT_THAT(comp.component_properties.depends_on.size(), Eq(1U));
    EXPECT_THAT(comp.component_properties.depends_on[0], Eq("other_comp"));
    EXPECT_THAT(comp.deployment_config.ready_timeout_ms, Eq(1500U));
    ASSERT_THAT(std::holds_alternative<ProcessConfig>(comp.process), IsTrue());
    const auto& process = std::get<ProcessConfig>(comp.process);
    ASSERT_THAT(process.alive_supervision.has_value(), IsTrue());
    EXPECT_THAT(process.alive_supervision->reporting_cycle_ms, Eq(500U));
    EXPECT_THAT(process.alive_supervision->failed_cycles_tolerance, Eq(2U));
    ASSERT_THAT(process.alive_supervision->min_indications.has_value(), IsTrue());
    EXPECT_THAT(*process.alive_supervision->min_indications, Eq(1U));
    ASSERT_THAT(process.alive_supervision->max_indications.has_value(), IsTrue());
    EXPECT_THAT(*process.alive_supervision->max_indications, Eq(3U));
    EXPECT_THAT(process.shutdown_timeout_ms, Eq(2500U));
    EXPECT_THAT(process.process_command.executablePath(), Eq("/opt/bin/my_binary"));
    EXPECT_THAT(process.process_command.arguments(), Eq(std::vector<std::string>{"--verbose"}));
    EXPECT_THAT(process.working_dir, Eq("/tmp"));
}

TEST_F(FlatbufferConfigLoaderTest, LoadSingleComponentWithFileState)
{
    RecordProperty("Description", "Loads a component whose ready_condition includes a file_state.");

    ::flatbuffers::FlatBufferBuilder fbb;

    auto bin_name = fbb.CreateString("my_binary");
    auto file_state =
        fb::CreateFileStateDirect(fbb, "/tmp/ready", fb::FileExistenceState::Exists, 10 /*polling_interval_ms*/);
    auto ready_cond =
        fb::CreateReadyCondition(fbb, 0 /*process_started*/, 0 /*running_reported*/, 0 /*process_exited*/, file_state);
    auto comp_props =
        fb::CreateComponentProperties(fbb, bin_name, 0 /*depends_on*/, 0 /*process_arguments*/, ready_cond);

    auto bin_dir = fbb.CreateString("/opt/bin");
    auto work_dir = fbb.CreateString("/tmp");
    auto sandbox = buildDefaultSandbox(fbb);
    auto deploy = fb::CreateDeploymentConfig(
        fbb,
        1500 /*ready_timeout_ms*/,
        2500 /*shutdown_timeout_ms*/,
        0 /*environmental_variables*/,
        bin_dir,
        work_dir,
        1 /*activation_attempts*/,
        0 /*activation_retry_delay_ms*/,
        0 /*recovery_action*/,
        sandbox);

    auto comp_name = fbb.CreateString("TestComponent");
    auto component = fb::CreateComponent(fbb, comp_name, comp_props, deploy);
    auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{component});

    auto result = loadBuffer(buildConfigWithComponents(fbb, comps));

    ASSERT_THAT(result.has_value(), IsTrue());
    ASSERT_THAT(result->graph().components_.size(), Eq(1U));

    const auto& comp = result->graph().components_[0];
    EXPECT_THAT(
        comp.component_properties.ready_condition,
        VariantWith<FileState>(FieldsAre(
            Eq("/tmp/ready"),
            Eq(FileExistenceState::Exists),
            Eq(std::chrono::milliseconds{10}),
            IsFalse() /*clean_exit_allowed*/)));
}

TEST_F(FlatbufferConfigLoaderTest, LoadRunTargets)
{
    RecordProperty("Description", "Loads Run Targets with dependencies and transition timeout.");

    ::flatbuffers::FlatBufferBuilder fbb;

    auto switch_target = fbb.CreateString("SafeState");
    auto switch_action = fb::CreateSwitchRunTargetAction(fbb, switch_target);
    auto rt_name = fbb.CreateString("Startup");
    auto rt_dep = fbb.CreateString("component_a");
    auto rt_deps = fbb.CreateVector(std::vector<::flatbuffers::Offset<::flatbuffers::String>>{rt_dep});
    auto rt = fb::CreateRunTarget(fbb, rt_name, rt_deps, 5000 /*transition_timeout_ms*/, switch_action);
    auto rts = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::RunTarget>>{rt});

    auto result = loadBuffer(buildConfigWithRunTargets(fbb, rts));

    ASSERT_THAT(result.has_value(), IsTrue());
    ASSERT_THAT(result->graph().run_targets_.size(), Eq(1U));

    const auto& target = result->graph().run_targets_[0];
    EXPECT_THAT(target.name, Eq("Startup"));
    ASSERT_THAT(target.depends_on.size(), Eq(1U));
    EXPECT_THAT(target.depends_on[0], Eq("component_a"));
    EXPECT_THAT(target.transition_timeout_ms, Eq(5000U));
    EXPECT_THAT(target.recovery_action.run_target, Eq("SafeState"));
}

TEST_F(FlatbufferConfigLoaderTest, ConfiguredOffRunTargetIsLoadedVerbatim)
{
    RecordProperty("Description", "An explicitly configured \"Off\" Run Target is loaded like any other Run Target.");

    ::flatbuffers::FlatBufferBuilder fbb;

    auto switch_target = fbb.CreateString("SafeState");
    auto switch_action = fb::CreateSwitchRunTargetAction(fbb, switch_target);
    auto rt_name = fbb.CreateString(kOffRunTargetName);
    auto rt = fb::CreateRunTarget(fbb, rt_name, 0 /*depends_on*/, 2000 /*transition_timeout_ms*/, switch_action);
    auto rts = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::RunTarget>>{rt});

    auto result = loadBuffer(buildConfigWithRunTargets(fbb, rts));

    ASSERT_THAT(result.has_value(), IsTrue());
    ASSERT_THAT(result->graph().run_targets_.size(), Eq(1U));
    EXPECT_THAT(result->graph().run_targets_[0].name, Eq(kOffRunTargetName));
    EXPECT_THAT(result->graph().run_targets_[0].transition_timeout_ms, Eq(2000U));
}

TEST_F(FlatbufferConfigLoaderTest, LoadFallbackRunTarget)
{
    RecordProperty("Description", "Loads fallback Run Target with all fields.");

    ::flatbuffers::FlatBufferBuilder fbb;

    auto fb_dep = fbb.CreateString("critical_comp");
    auto fb_deps = fbb.CreateVector(std::vector<::flatbuffers::Offset<::flatbuffers::String>>{fb_dep});
    auto fallback = fb::CreateFallbackRunTarget(fbb, fb_deps, 10000 /*transition_timeout_ms*/);

    auto alive_sup = fb::CreateAliveSupervision(fbb, 1000 /*evaluation_cycle_ms*/);
    auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{});
    auto rts = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::RunTarget>>{});
    auto irt = fbb.CreateString("Startup");
    auto config = fb::CreateLaunchManagerConfig(
        fbb,
        FlatbufferConfigLoader::kExpectedSchemaVersion,
        comps,
        rts,
        irt,
        fallback,
        alive_sup,
        16U /*worker_threads*/);

    auto result = loadBuffer(finishBuffer(fbb, config));

    ASSERT_THAT(result.has_value(), IsTrue());
    const auto& fb = result->graph().fallback_run_target_;
    ASSERT_THAT(fb.depends_on.size(), Eq(1U));
    EXPECT_THAT(fb.depends_on[0], Eq("critical_comp"));
    EXPECT_THAT(fb.transition_timeout_ms, Eq(10000U));
}

TEST_F(FlatbufferConfigLoaderTest, LoadAliveSupervision)
{
    RecordProperty("Description", "Loads global alive supervision config.");

    ::flatbuffers::FlatBufferBuilder fbb;

    auto alive_sup = fb::CreateAliveSupervision(fbb, 250 /*evaluation_cycle_ms*/);
    auto fallback = fb::CreateFallbackRunTarget(fbb, 0 /*depends_on*/, 1000 /*transition_timeout_ms*/);
    auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{});
    auto rts = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::RunTarget>>{});
    auto irt = fbb.CreateString("Startup");
    auto config = fb::CreateLaunchManagerConfig(
        fbb,
        FlatbufferConfigLoader::kExpectedSchemaVersion,
        comps,
        rts,
        irt,
        fallback,
        alive_sup,
        16U /*worker_threads*/);

    auto result = loadBuffer(finishBuffer(fbb, config));

    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->aliveSupervision().evaluation_cycle_ms, Eq(250U));
    EXPECT_THAT(result->aliveSupervision().enabled, IsTrue());
}

TEST_F(FlatbufferConfigLoaderTest, LoadActivationAttempts)
{
    RecordProperty("Description", "activation_attempts is carried through to the deployment config of a component.");

    ::flatbuffers::FlatBufferBuilder fbb;

    auto bin_dir = fbb.CreateString("/opt");
    auto work_dir = fbb.CreateString("/tmp");
    auto sandbox = buildDefaultSandbox(fbb);
    auto deploy = fb::CreateDeploymentConfig(
        fbb,
        1000 /*ready_timeout_ms*/,
        1000 /*shutdown_timeout_ms*/,
        0 /*environmental_variables*/,
        bin_dir,
        work_dir,
        3 /*activation_attempts*/,
        0 /*activation_retry_delay_ms*/,
        0 /*recovery_action*/,
        sandbox);

    auto comp = buildDefaultComponent(fbb, "restart_comp", buildDefaultComponentProperties(fbb), deploy);
    auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{comp});

    auto result = loadBuffer(buildConfigWithComponents(fbb, comps));

    ASSERT_THAT(result.has_value(), IsTrue());
    ASSERT_THAT(result->graph().components_.size(), Eq(1U));
    EXPECT_THAT(result->graph().components_[0].deployment_config.activation_attempts, Eq(3U));
}

TEST_F(FlatbufferConfigLoaderTest, LoadSwitchRunTargetAction)
{
    RecordProperty("Description", "Recovery action variant holds SwitchRunTargetAction.");

    ::flatbuffers::FlatBufferBuilder fbb;

    auto target_name = fbb.CreateString("fallback_run_target");
    auto switch_action = fb::CreateSwitchRunTargetAction(fbb, target_name);
    auto rt_name = fbb.CreateString("Startup");
    auto rt = fb::CreateRunTarget(fbb, rt_name, 0 /*depends_on*/, 1000 /*transition_timeout_ms*/, switch_action);
    auto rts = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::RunTarget>>{rt});

    auto result = loadBuffer(buildConfigWithRunTargets(fbb, rts));

    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->graph().run_targets_[0].recovery_action.run_target, Eq("fallback_run_target"));
}

TEST_F(FlatbufferConfigLoaderTest, LoadSandbox)
{
    RecordProperty("Description", "Loads sandbox config including optional fields.");

    ::flatbuffers::FlatBufferBuilder fbb;

    auto sec_policy = fbb.CreateString("strict");
    auto supp_gids = fbb.CreateVector(std::vector<int64_t>{100, 200});
    auto rlimit_as = fb::CreateRlimit(fbb, fb::RlimitResource::POSIX_RLIMIT_AS, 4096U, 4096U);
    auto rlimit_cpu =
        fb::CreateRlimit(fbb, fb::RlimitResource::POSIX_RLIMIT_CPU, 80U, std::numeric_limits<uint64_t>::max());
    auto rlimits = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Rlimit>>{rlimit_as, rlimit_cpu});
    auto sandbox = fb::CreateSandbox(
        fbb,
        1000 /*uid*/,
        1000 /*gid*/,
        supp_gids,
        sec_policy,
        fb::SchedulingPolicy::FIFO,
        50 /*scheduling_priority*/,
        rlimits,
        3 /*affinity_mask*/,
        63 /*umask, 077 in octal*/);

    auto bin_dir = fbb.CreateString("/opt");
    auto work_dir = fbb.CreateString("/tmp");
    auto deploy = fb::CreateDeploymentConfig(
        fbb,
        500 /*ready_timeout_ms*/,
        500 /*shutdown_timeout_ms*/,
        0 /*environmental_variables*/,
        bin_dir,
        work_dir,
        1 /*activation_attempts*/,
        0 /*activation_retry_delay_ms*/,
        0 /*recovery_action*/,
        sandbox);

    auto comp = buildDefaultComponent(fbb, "sandboxed_comp", buildDefaultComponentProperties(fbb), deploy);
    auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{comp});

    auto result = loadBuffer(buildConfigWithComponents(fbb, comps));

    ASSERT_THAT(result.has_value(), IsTrue());
    ASSERT_THAT(result->graph().components_.size(), Eq(1U));

    const auto& sb = std::get<ProcessConfig>(result->graph().components_[0].process).sandbox;
    EXPECT_THAT(sb.uid, Eq(1000U));
    EXPECT_THAT(sb.gid, Eq(1000U));
    EXPECT_THAT(sb.supplementary_group_ids, Eq(std::vector<gid_t>{100, 200}));
    ASSERT_THAT(sb.security_policy.has_value(), IsTrue());
    EXPECT_THAT(sb.security_policy.value(), Eq("strict"));
    EXPECT_THAT(sb.scheduling_policy, Eq(SCHED_FIFO));
    EXPECT_THAT(sb.scheduling_priority, Eq(50));
    ASSERT_THAT(sb.rlimits.size(), Eq(2U));
    EXPECT_THAT(sb.rlimits[0].resource, Eq(RLIMIT_AS));
    EXPECT_THAT(sb.rlimits[0].limit.rlim_cur, Eq(4096U));
    EXPECT_THAT(sb.rlimits[0].limit.rlim_max, Eq(4096U));
    EXPECT_THAT(sb.rlimits[1].resource, Eq(RLIMIT_CPU));
    EXPECT_THAT(sb.rlimits[1].limit.rlim_cur, Eq(80U));
    EXPECT_THAT(sb.rlimits[1].limit.rlim_max, Eq(RLIM_INFINITY));
    ASSERT_THAT(sb.affinity_mask.has_value(), IsTrue());
    EXPECT_THAT(sb.affinity_mask.value(), Eq(3U));
    ASSERT_THAT(sb.umask.has_value(), IsTrue());
    EXPECT_THAT(sb.umask.value(), Eq(63U));
}

TEST_F(FlatbufferConfigLoaderTest, LoadSandboxWithoutAffinityMaskHasNoValue)
{
    RecordProperty("Description", "Sandbox without affinity_mask configured leaves it as std::nullopt.");

    ::flatbuffers::FlatBufferBuilder fbb;

    auto sandbox = buildDefaultSandbox(fbb);

    auto bin_dir = fbb.CreateString("/opt");
    auto work_dir = fbb.CreateString("/tmp");
    auto deploy = fb::CreateDeploymentConfig(
        fbb,
        500 /*ready_timeout_ms*/,
        500 /*shutdown_timeout_ms*/,
        0 /*environmental_variables*/,
        bin_dir,
        work_dir,
        1 /*activation_attempts*/,
        0 /*activation_retry_delay_ms*/,
        0 /*recovery_action*/,
        sandbox);

    auto comp = buildDefaultComponent(fbb, "unsandboxed_comp", buildDefaultComponentProperties(fbb), deploy);
    auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{comp});

    auto result = loadBuffer(buildConfigWithComponents(fbb, comps));

    ASSERT_THAT(result.has_value(), IsTrue());
    ASSERT_THAT(result->graph().components_.size(), Eq(1U));

    const auto& sb = std::get<ProcessConfig>(result->graph().components_[0].process).sandbox;
    EXPECT_THAT(sb.affinity_mask.has_value(), IsFalse());
}

TEST_F(FlatbufferConfigLoaderTest, LoadComponentAliveSupervision)
{
    RecordProperty("Description", "Per-component alive supervision is mapped correctly.");

    ::flatbuffers::FlatBufferBuilder fbb;

    auto comp_alive_sup = fb::CreateComponentAliveSupervision(
        fbb, 1000 /*reporting_cycle_ms*/, 3 /*failed_cycles_tolerance*/, 2 /*min_indications*/, 5 /*max_indications*/);
    auto bin_name = fbb.CreateString("supervised_bin");
    auto ready_cond = fb::CreateReadyCondition(fbb, 0 /*process_started*/, fb::CreateRunningReported(fbb));
    auto comp_props = fb::CreateComponentProperties(
        fbb, bin_name, 0 /*depends_on*/, 0 /*process_arguments*/, ready_cond, comp_alive_sup);

    auto comp = buildDefaultComponent(fbb, "supervised_comp", comp_props);
    auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{comp});

    auto result = loadBuffer(buildConfigWithComponents(fbb, comps));

    ASSERT_THAT(result.has_value(), IsTrue());
    const auto& as = std::get<ProcessConfig>(result->graph().components_[0].process).alive_supervision;
    ASSERT_THAT(as.has_value(), IsTrue());
    EXPECT_THAT(as->reporting_cycle_ms, Eq(1000U));
    EXPECT_THAT(as->failed_cycles_tolerance, Eq(3U));
    ASSERT_THAT(as->min_indications.has_value(), IsTrue());
    EXPECT_THAT(*as->min_indications, Eq(2U));
    ASSERT_THAT(as->max_indications.has_value(), IsTrue());
    EXPECT_THAT(*as->max_indications, Eq(5U));
    EXPECT_THAT(
        hasEnvironmentalVariable(
            std::get<ProcessConfig>(result->graph().components_[0].process),
            kAliveSupervisionGloballyDisabledEnvVar,
            "1"),
        IsFalse());
}

TEST_F(FlatbufferConfigLoaderTest, GlobalAliveSupervisionSwitchDisablesComponentSupervision)
{
    RecordProperty(
        "Description",
        "With the global alive supervision switch off, no component is supervised, whatever it configures. Only a "
        "component that configures alive supervision is told so by an environment variable.");
    RecordProperty("PartiallyVerifies", "comp_req__launch_man__alive_global_switch");

    ::flatbuffers::FlatBufferBuilder fbb;

    auto comp_alive_sup = fb::CreateComponentAliveSupervision(
        fbb, 1000 /*reporting_cycle_ms*/, 3 /*failed_cycles_tolerance*/, 2 /*min_indications*/, 5 /*max_indications*/);
    auto bin_name = fbb.CreateString("supervised_bin");
    auto ready_cond = fb::CreateReadyCondition(fbb, 0 /*process_started*/, fb::CreateRunningReported(fbb));
    auto comp_props = fb::CreateComponentProperties(
        fbb, bin_name, 0 /*depends_on*/, 0 /*process_arguments*/, ready_cond, comp_alive_sup);

    auto supervised = buildDefaultComponent(fbb, "supervised_comp", comp_props);
    auto unsupervised = buildDefaultComponent(fbb, "unsupervised_comp");
    auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{supervised, unsupervised});

    auto result = loadBuffer(buildConfigWithComponents(fbb, comps, false /*alive_supervision_enabled*/));

    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->aliveSupervision().enabled, IsFalse());
    ASSERT_THAT(result->graph().components_.size(), Eq(2U));
    const auto& supervised_process = std::get<ProcessConfig>(result->graph().components_[0].process);
    EXPECT_THAT(supervised_process.alive_supervision.has_value(), IsFalse());
    EXPECT_THAT(hasEnvironmentalVariable(supervised_process, kAliveSupervisionGloballyDisabledEnvVar, "1"), IsTrue());
    const auto& unsupervised_process = std::get<ProcessConfig>(result->graph().components_[1].process);
    EXPECT_THAT(
        hasEnvironmentalVariable(unsupervised_process, kAliveSupervisionGloballyDisabledEnvVar, "1"), IsFalse());
}

TEST_F(FlatbufferConfigLoaderTest, LoadEnvironmentalVariables)
{
    RecordProperty("Description", "Environmental variables are stored as key=value strings.");

    ::flatbuffers::FlatBufferBuilder fbb;

    auto k1 = fbb.CreateString("PATH");
    auto v1 = fbb.CreateString("/usr/bin");
    auto ev1 = fb::CreateEnvironmentalVariable(fbb, k1, v1);
    auto k2 = fbb.CreateString("HOME");
    auto v2 = fbb.CreateString("/root");
    auto ev2 = fb::CreateEnvironmentalVariable(fbb, k2, v2);
    auto env_vars = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::EnvironmentalVariable>>{ev1, ev2});

    auto bin_dir = fbb.CreateString("/opt");
    auto work_dir = fbb.CreateString("/tmp");
    auto sandbox = buildDefaultSandbox(fbb);
    auto deploy = fb::CreateDeploymentConfig(
        fbb,
        500 /*ready_timeout_ms*/,
        500 /*shutdown_timeout_ms*/,
        env_vars,
        bin_dir,
        work_dir,
        1 /*activation_attempts*/,
        0 /*activation_retry_delay_ms*/,
        0 /*recovery_action*/,
        sandbox);

    auto comp = buildDefaultComponent(fbb, "env_comp", buildDefaultComponentProperties(fbb), deploy);
    auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{comp});

    auto result = loadBuffer(buildConfigWithComponents(fbb, comps));

    ASSERT_THAT(result.has_value(), IsTrue());
    const auto& env = std::get<ProcessConfig>(result->graph().components_[0].process).environmental_variables;
    ASSERT_THAT(env.size(), Eq(2U));
    auto it = env.begin();
    EXPECT_THAT(it->key(), Eq("PATH"));
    EXPECT_THAT(it->value(), Eq("/usr/bin"));
    ++it;
    EXPECT_THAT(it->key(), Eq("HOME"));
    EXPECT_THAT(it->value(), Eq("/root"));
    ASSERT_THAT(env.size(), Eq(2U));
    EXPECT_THAT(env.envp()[0], StrEq("PATH=/usr/bin"));
    EXPECT_THAT(env.envp()[1], StrEq("HOME=/root"));
    EXPECT_THAT(env.envp()[2], IsNull());
}

TEST_F(FlatbufferConfigLoaderTest, LoadMultipleComponents)
{
    RecordProperty("Description", "Multiple components are all present and in order.");

    ::flatbuffers::FlatBufferBuilder fbb;

    auto comp_a = buildDefaultComponent(fbb, "CompA");
    auto comp_b = buildDefaultComponent(fbb, "CompB");
    auto comp_c = buildDefaultComponent(fbb, "CompC");
    auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{comp_a, comp_b, comp_c});

    auto result = loadBuffer(buildConfigWithComponents(fbb, comps));

    ASSERT_THAT(result.has_value(), IsTrue());
    ASSERT_THAT(result->graph().components_.size(), Eq(3U));
    EXPECT_THAT(result->graph().components_[0].name, Eq("CompA"));
    EXPECT_THAT(result->graph().components_[1].name, Eq("CompB"));
    EXPECT_THAT(result->graph().components_[2].name, Eq("CompC"));
}

// ============================================================================
// Optional field tests
// ============================================================================

TEST_F(FlatbufferConfigLoaderTest, OptionalReadyConditionAbsent)
{
    RecordProperty("Description", "A component without ready_condition has no ready condition.");

    ::flatbuffers::FlatBufferBuilder fbb;

    auto bin_name = fbb.CreateString("no_rc_bin");
    auto comp_props = fb::CreateComponentProperties(fbb, bin_name);

    auto comp = buildDefaultComponent(fbb, "no_rc_comp", comp_props);
    auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{comp});

    auto result = loadBuffer(buildConfigWithComponents(fbb, comps));

    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(
        result->graph().components_[0].component_properties.ready_condition, VariantWith<std::monostate>(::testing::_));
}

TEST_F(FlatbufferConfigLoaderTest, LoadComponentWithoutProcess)
{
    RecordProperty("Description", "A component without binary_name is loaded as a component without a process.");

    ::flatbuffers::FlatBufferBuilder fbb;

    auto dep = fbb.CreateString("other_comp");
    auto deps_vec = fbb.CreateVector(std::vector<::flatbuffers::Offset<::flatbuffers::String>>{dep});
    auto comp_props = fb::CreateComponentProperties(fbb, 0 /*binary_name*/, deps_vec);
    auto deploy = fb::CreateDeploymentConfig(
        fbb,
        1000 /*ready_timeout_ms*/,
        ::flatbuffers::nullopt /*shutdown_timeout_ms*/,
        0 /*environmental_variables*/,
        0 /*bin_dir*/,
        0 /*working_dir*/,
        1 /*activation_attempts*/,
        0 /*activation_retry_delay_ms*/,
        0 /*recovery_action*/,
        0 /*sandbox*/);
    auto comp_name = fbb.CreateString("group_comp");
    auto comp = fb::CreateComponent(fbb, comp_name, comp_props, deploy);
    auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{comp});

    auto result = loadBuffer(buildConfigWithComponents(fbb, comps));

    ASSERT_THAT(result.has_value(), IsTrue());
    const auto& loaded = result->graph().components_[0];
    EXPECT_THAT(loaded.name, Eq("group_comp"));
    EXPECT_THAT(std::holds_alternative<std::monostate>(loaded.process), IsTrue());
    EXPECT_THAT(loaded.component_properties.depends_on, Eq(std::vector<std::string>{"other_comp"}));
}

// ============================================================================
// Error path tests
// ============================================================================

TEST_F(FlatbufferConfigLoaderTest, LoadBufferFailsWithNoSuchFileReturnsFileNotFound)
{
    RecordProperty("Description", "When LoadBuffer fails with ENOENT, returns FileNotFound error.");
    RecordProperty("PartiallyVerifies", "comp_req__launch_man__comp_dep_ver_run_time");

    MockBufferLoader::result_ = score::cpp::make_unexpected(score::os::Error::createFromErrno(ENOENT));

    auto result = loader_.load(kTestPath);

    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::FileNotFound));
}

TEST_F(FlatbufferConfigLoaderTest, LoadBufferFailsWithPermissionDeniedReturnsInsufficientPermission)
{
    RecordProperty("Description", "When LoadBuffer fails with EACCES, returns InsufficientPermission error.");
    RecordProperty("PartiallyVerifies", "comp_req__launch_man__comp_dep_ver_run_time");

    MockBufferLoader::result_ = score::cpp::make_unexpected(score::os::Error::createFromErrno(EACCES));

    auto result = loader_.load(kTestPath);

    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InsufficientPermission));
}

TEST_F(FlatbufferConfigLoaderTest, LoadBufferFailsWithGenericErrorReturnsGeneralError)
{
    RecordProperty("Description", "When LoadBuffer fails with a generic OS error, returns GeneralError.");
    RecordProperty("PartiallyVerifies", "comp_req__launch_man__comp_dep_ver_run_time");

    MockBufferLoader::result_ = score::cpp::make_unexpected(score::os::Error::createFromErrno(EIO));

    auto result = loader_.load(kTestPath);

    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::GeneralError));
}

TEST_F(FlatbufferConfigLoaderTest, CorruptedBufferReturnsInvalidFormat)
{
    RecordProperty("Description", "Corrupted binary data returns InvalidFormat error.");
    RecordProperty("PartiallyVerifies", "comp_req__launch_man__comp_dep_ver_run_time");

    auto result = loadBuffer({0xDE, 0xAD, 0xBE, 0xEF, 0x00, 0x01, 0x02, 0x03});

    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(FlatbufferConfigLoaderTest, WrongSchemaVersionReturnsUnsupportedVersion)
{
    RecordProperty("Description", "A config with an unexpected schema_version returns UnsupportedVersion.");
    RecordProperty("PartiallyVerifies", "comp_req__launch_man__comp_dep_ver_run_time");

    auto result = loadBuffer(buildMinimalConfig(FlatbufferConfigLoader::kExpectedSchemaVersion + 1, "Startup"));

    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::UnsupportedVersion));
}

// ============================================================================
// Missing required field tests (loader-level)
// ============================================================================

TEST_F(FlatbufferConfigLoaderTest, MissingSchemaVersionReturnsInvalidFormat)
{
    RecordProperty("Description", "A config without schema_version returns InvalidFormat.");
    RecordProperty("PartiallyVerifies", "comp_req__launch_man__comp_dep_ver_run_time");

    ::flatbuffers::FlatBufferBuilder fbb;
    auto irt = fbb.CreateString("Startup");
    auto fallback = fb::CreateFallbackRunTarget(fbb, 0, 1000);
    auto alive_sup = fb::CreateAliveSupervision(fbb, 1000);
    auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{});
    auto rts = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::RunTarget>>{});
    auto config =
        fb::CreateLaunchManagerConfig(fbb, std::nullopt, comps, rts, irt, fallback, alive_sup, 16U /*worker_threads*/);

    auto result = loadBuffer(finishBuffer(fbb, config));

    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(FlatbufferConfigLoaderTest, MissingWorkerThreadsReturnsInvalidFormat)
{
    RecordProperty("Description", "A config without worker_threads returns InvalidFormat.");
    RecordProperty("PartiallyVerifies", "comp_req__launch_man__comp_dep_ver_run_time");

    ::flatbuffers::FlatBufferBuilder fbb;
    auto irt = fbb.CreateString("Startup");
    auto fallback = fb::CreateFallbackRunTarget(fbb, 0, 1000);
    auto alive_sup = fb::CreateAliveSupervision(fbb, 1000);
    auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{});
    auto rts = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::RunTarget>>{});
    auto config = fb::CreateLaunchManagerConfig(
        fbb, FlatbufferConfigLoader::kExpectedSchemaVersion, comps, rts, irt, fallback, alive_sup, std::nullopt);

    auto result = loadBuffer(finishBuffer(fbb, config));

    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

// ============================================================================
// Boundary tests
// ============================================================================

struct NumberOfAttemptsParameterizedTestParams
{
    // Using uint_16_t to we can represent values > 255,
    // so we can test overflow of uint8_t
    std::uint16_t input;
    // Whether loading succeeds. 0 (also reached by overflow of 256) is rejected, as at least one attempt is required.
    bool valid;
};

class NumberOfAttemptsParameterizedTest : public FlatbufferConfigLoaderTest,
                                          public ::testing::WithParamInterface<NumberOfAttemptsParameterizedTestParams>
{
};

TEST_P(
    NumberOfAttemptsParameterizedTest,
    GivenNumberOfAttemptsBoundaryValues_WhenFlatbufferLoaded_ThenNumberOfAttemptsIsValid)
{
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty(
        "Description",
        "Given upper and lower boundary values for activation_attempts: [0, 1, 2, 254, 255, 256]. "
        "And a valid boundary of 1 to 255 inclusive. "
        "When the flatbuffer is loaded. "
        "Then values within the boundary are preserved. "
        "And 0, as well as 256 which overflows to 0, is rejected. ");

    // Given
    ::flatbuffers::FlatBufferBuilder fbb;
    const std::uint16_t NUMBER_OF_ATTEMPTS = GetParam().input;
    auto bin_dir = fbb.CreateString("/opt");
    auto work_dir = fbb.CreateString("/tmp");
    auto sandbox = buildDefaultSandbox(fbb);
    auto deploy = fb::CreateDeploymentConfig(
        fbb,
        1000 /*ready_timeout_ms*/,
        1000 /*shutdown_timeout_ms*/,
        0 /*environmental_variables*/,
        bin_dir,
        work_dir,
        NUMBER_OF_ATTEMPTS /*activation_attempts*/,
        0 /*activation_retry_delay_ms*/,
        0 /*recovery_action*/,
        sandbox);

    auto comp = buildDefaultComponent(fbb, "restart_comp", buildDefaultComponentProperties(fbb), deploy);
    auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{comp});

    // When
    auto result = loadBuffer(buildConfigWithComponents(fbb, comps));

    // Then
    if (!GetParam().valid)
    {
        ASSERT_THAT(result.has_value(), IsFalse());
        EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
        return;
    }
    ASSERT_THAT(result.has_value(), IsTrue());
    ASSERT_THAT(result->graph().components_.size(), Eq(1U));
    EXPECT_THAT(result->graph().components_[0].deployment_config.activation_attempts, Eq(GetParam().input));
}

INSTANTIATE_TEST_SUITE_P(
    NumberOfAttemptsBoundaryValues,
    NumberOfAttemptsParameterizedTest,
    ::testing::Values(
        NumberOfAttemptsParameterizedTestParams{0U, false},
        NumberOfAttemptsParameterizedTestParams{1U, true},
        NumberOfAttemptsParameterizedTestParams{2U, true},
        NumberOfAttemptsParameterizedTestParams{254U, true},
        NumberOfAttemptsParameterizedTestParams{255U, true},
        NumberOfAttemptsParameterizedTestParams{256U, false}));

struct WorkerThreadsParameterizedTestParams
{
    std::uint32_t input;
    // Whether loading succeeds. Only values from kMinWorkerThreads to kMaxWorkerThreads are accepted.
    bool valid;
};

class WorkerThreadsParameterizedTest : public FlatbufferConfigLoaderTest,
                                       public ::testing::WithParamInterface<WorkerThreadsParameterizedTestParams>
{
};

TEST_P(WorkerThreadsParameterizedTest, GivenWorkerThreadsBoundaryValues_WhenFlatbufferLoaded_ThenWorkerThreadsIsValid)
{
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty(
        "Description",
        "Given upper and lower boundary values for worker_threads: [0, 3, 4, 5, 63, 64, 65]. "
        "And a valid boundary of 4 to 64 inclusive. "
        "When the flatbuffer is loaded. "
        "Then values within the boundary are preserved. "
        "And values outside the boundary are rejected. ");

    // Given
    ::flatbuffers::FlatBufferBuilder fbb;
    auto irt = fbb.CreateString("Startup");
    auto fallback = fb::CreateFallbackRunTarget(fbb, 0, 1000);
    auto alive_sup = fb::CreateAliveSupervision(fbb, 1000);
    auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{});
    auto rts = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::RunTarget>>{});
    auto config = fb::CreateLaunchManagerConfig(
        fbb, FlatbufferConfigLoader::kExpectedSchemaVersion, comps, rts, irt, fallback, alive_sup, GetParam().input);

    // When
    auto result = loadBuffer(finishBuffer(fbb, config));

    // Then
    if (!GetParam().valid)
    {
        ASSERT_THAT(result.has_value(), IsFalse());
        EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
        return;
    }
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->graph().worker_threads_, Eq(GetParam().input));
}

INSTANTIATE_TEST_SUITE_P(
    WorkerThreadsBoundaryValues,
    WorkerThreadsParameterizedTest,
    ::testing::Values(
        WorkerThreadsParameterizedTestParams{0U, false},
        WorkerThreadsParameterizedTestParams{FlatbufferConfigLoader::kMinWorkerThreads - 1U, false},
        WorkerThreadsParameterizedTestParams{FlatbufferConfigLoader::kMinWorkerThreads, true},
        WorkerThreadsParameterizedTestParams{FlatbufferConfigLoader::kMinWorkerThreads + 1U, true},
        WorkerThreadsParameterizedTestParams{FlatbufferConfigLoader::kMaxWorkerThreads - 1U, true},
        WorkerThreadsParameterizedTestParams{FlatbufferConfigLoader::kMaxWorkerThreads, true},
        WorkerThreadsParameterizedTestParams{FlatbufferConfigLoader::kMaxWorkerThreads + 1U, false}));

}  // namespace
}  // namespace score::mw::lifecycle::internal::configuration
