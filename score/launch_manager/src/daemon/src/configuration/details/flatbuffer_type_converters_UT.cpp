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
#include "score/launch_manager/src/daemon/src/configuration/details/flatbuffer_type_converters.hpp"
#include "score/launch_manager/src/daemon/src/configuration/details/lm_flatcfg_generated.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <sched.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <chrono>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <type_traits>
#include <variant>
#include <vector>

namespace score::mw::lifecycle::internal::configuration
{
namespace
{

namespace fb = score::mw::lifecycle::internal::configuration::fb;

using ::testing::Eq;
using ::testing::IsFalse;
using ::testing::IsTrue;

// ============================================================================
// Helper: build a default Sandbox flatbuffer offset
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

// ============================================================================
// Helper: build a complete Component flatbuffer
// ============================================================================

/// @brief Kind of ready condition to put into the component properties.
enum class ReadyConditionKind
{
    kNone,
    kProcessStarted,
    kRunningReported,
    kProcessExited,
    kFileState,
    kDelay,
};

/// @brief Settings of a component built by buildComponentOffset().
struct ComponentParams
{
    std::optional<std::string> binary_name{"my_binary"};
    ReadyConditionKind ready_condition{ReadyConditionKind::kProcessStarted};
    std::uint32_t delay_ms{500U};
    bool clean_exit_allowed{false};
    bool with_process_arguments{true};
    bool with_alive_supervision{false};
    ::flatbuffers::Optional<fb::Role> role{::flatbuffers::nullopt};
    std::string name{"TestComp"};
    std::uint32_t ready_timeout_ms{1500U};
    ::flatbuffers::Optional<uint32_t> shutdown_timeout_ms{2500U};
    bool with_bin_dir{true};
    bool with_working_dir{true};
    bool with_sandbox{true};
};

::flatbuffers::Offset<fb::ReadyCondition> buildReadyCondition(
    ::flatbuffers::FlatBufferBuilder& fbb,
    const ReadyConditionKind kind,
    const std::uint32_t delay_ms,
    const bool clean_exit_allowed = false)
{
    switch (kind)
    {
        case ReadyConditionKind::kNone:
            return 0;
        case ReadyConditionKind::kProcessStarted:
            return fb::CreateReadyCondition(fbb, fb::CreateProcessStarted(fbb, clean_exit_allowed));
        case ReadyConditionKind::kRunningReported:
            return fb::CreateReadyCondition(
                fbb, 0 /*process_started*/, fb::CreateRunningReported(fbb, clean_exit_allowed));
        case ReadyConditionKind::kProcessExited:
            return fb::CreateReadyCondition(
                fbb, 0 /*process_started*/, 0 /*running_reported*/, fb::CreateProcessExited(fbb));
        case ReadyConditionKind::kFileState:
            return fb::CreateReadyCondition(
                fbb,
                0 /*process_started*/,
                0 /*running_reported*/,
                0 /*process_exited*/,
                fb::CreateFileStateDirect(fbb, "/tmp/ready", fb::FileExistenceState::Exists, 10, clean_exit_allowed));
        case ReadyConditionKind::kDelay:
            return fb::CreateReadyCondition(
                fbb,
                0 /*process_started*/,
                0 /*running_reported*/,
                0 /*process_exited*/,
                0 /*file_state*/,
                fb::CreateDelay(fbb, delay_ms, clean_exit_allowed));
    }
    return 0;
}

/// @brief Builds a Component flatbuffer in @p fbb without finishing the buffer.
::flatbuffers::Offset<fb::Component> buildComponentOffset(
    ::flatbuffers::FlatBufferBuilder& fbb,
    const ComponentParams& params)
{
    ::flatbuffers::Offset<::flatbuffers::String> bin_name{};
    if (params.binary_name.has_value())
    {
        bin_name = fbb.CreateString(*params.binary_name);
    }
    auto depends_on = fbb.CreateVectorOfStrings(std::vector<std::string>{"other"});
    ::flatbuffers::Offset<::flatbuffers::Vector<::flatbuffers::Offset<::flatbuffers::String>>> process_args{};
    if (params.with_process_arguments)
    {
        process_args = fbb.CreateVectorOfStrings(std::vector<std::string>{"--flag"});
    }
    auto ready_cond = buildReadyCondition(fbb, params.ready_condition, params.delay_ms, params.clean_exit_allowed);
    ::flatbuffers::Offset<fb::ComponentAliveSupervision> alive_supervision{};
    if (params.with_alive_supervision)
    {
        alive_supervision = fb::CreateComponentAliveSupervision(
            fbb, 500 /*reporting_cycle_ms*/, 2 /*failed_cycles_tolerance*/, 1 /*min_indications*/);
    }
    auto comp_props = fb::CreateComponentProperties(
        fbb, bin_name, depends_on, process_args, ready_cond, alive_supervision, params.role);

    ::flatbuffers::Offset<::flatbuffers::String> bin_dir{};
    if (params.with_bin_dir)
    {
        bin_dir = fbb.CreateString("/opt/bin");
    }
    ::flatbuffers::Offset<::flatbuffers::String> work_dir{};
    if (params.with_working_dir)
    {
        work_dir = fbb.CreateString("/tmp");
    }
    ::flatbuffers::Offset<fb::Sandbox> sandbox{};
    if (params.with_sandbox)
    {
        sandbox = buildDefaultSandbox(fbb);
    }
    auto deploy = fb::CreateDeploymentConfig(
        fbb,
        params.ready_timeout_ms,
        params.shutdown_timeout_ms,
        0 /*environmental_variables*/,
        bin_dir,
        work_dir,
        1 /*activation_attempts*/,
        0 /*activation_retry_delay_ms*/,
        0 /*recovery_action*/,
        sandbox);
    auto comp_name = fbb.CreateString(params.name);
    return fb::CreateComponent(fbb, comp_name, comp_props, deploy);
}

/// @brief Builds and finishes a Component flatbuffer in @p fbb, and returns its root.
const fb::Component* buildComponent(::flatbuffers::FlatBufferBuilder& fbb, const ComponentParams& params)
{
    fbb.Finish(buildComponentOffset(fbb, params));
    return ::flatbuffers::GetRoot<fb::Component>(fbb.GetBufferPointer());
}

/// @brief Builds and finishes a ReadyCondition flatbuffer in @p fbb, and returns its root.
const fb::ReadyCondition* buildRootReadyCondition(
    ::flatbuffers::FlatBufferBuilder& fbb,
    const ReadyConditionKind kind,
    const std::uint32_t delay_ms = 500U,
    const bool clean_exit_allowed = false)
{
    fbb.Finish(buildReadyCondition(fbb, kind, delay_ms, clean_exit_allowed));
    return ::flatbuffers::GetRoot<fb::ReadyCondition>(fbb.GetBufferPointer());
}

// ============================================================================
// Common base fixture
// ============================================================================

class TypeConverterTestBase : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "interface-test");
        RecordProperty("DerivationTechnique", "explorative-testing");
    }
};

// ============================================================================
// Enum conversion tests
// ============================================================================

class EnumConversionTest : public TypeConverterTestBase
{
};

TEST_F(EnumConversionTest, ConvertRoleStateManager)
{
    RecordProperty("Description", "convertRole maps StateManager.");

    EXPECT_THAT(convertRole(fb::Role::StateManager), Eq(Role::StateManager));
}

TEST_F(EnumConversionTest, ConvertRoleUnknownDies)
{
    RecordProperty("Description", "convertRole fires an assertion if an undefined enum is given.");
    EXPECT_DEATH(static_cast<void>(convertRole(static_cast<fb::Role>(static_cast<int>(fb::Role::MAX) + 1))), ".*");
}

struct SchedulingPolicyTestParam
{
    fb::SchedulingPolicy fb_policy;
    int32_t expected_posix_value;
    const char* name;
};

class SchedulingPolicyTest : public TypeConverterTestBase,
                             public ::testing::WithParamInterface<SchedulingPolicyTestParam>
{
};

TEST_P(SchedulingPolicyTest, ConvertsToExpectedPosixValue)
{
    RecordProperty("Description", "Scheduling policy enum maps to correct POSIX value.");

    auto result = convertSchedulingPolicy(GetParam().fb_policy);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(*result, Eq(GetParam().expected_posix_value));
}

INSTANTIATE_TEST_SUITE_P(
    SchedulingPolicies,
    SchedulingPolicyTest,
    ::testing::Values(
        SchedulingPolicyTestParam{fb::SchedulingPolicy::OTHER, SCHED_OTHER, "SCHED_OTHER"},
        SchedulingPolicyTestParam{fb::SchedulingPolicy::FIFO, SCHED_FIFO, "SCHED_FIFO"},
        SchedulingPolicyTestParam{fb::SchedulingPolicy::RR, SCHED_RR, "SCHED_RR"}),
    [](const ::testing::TestParamInfo<SchedulingPolicyTestParam>& param_info) {
        return param_info.param.name;
    });

TEST_F(EnumConversionTest, ConvertSchedulingPolicyUnsupported)
{
    RecordProperty("Description", "An unsupported scheduling policy value returns InvalidFormat.");
    auto result = convertSchedulingPolicy(static_cast<fb::SchedulingPolicy>(99));
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

// ============================================================================
// String/vector helper tests
// ============================================================================

class StringHelperTest : public TypeConverterTestBase
{
};

TEST_F(StringHelperTest, SafeStringReturnsValueWhenNotNull)
{
    RecordProperty("Description", "safeString returns the string value when pointer is non-null.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto str = fbb.CreateString("hello");
    fbb.Finish(str);
    const auto* ptr = ::flatbuffers::GetRoot<::flatbuffers::String>(fbb.GetBufferPointer());
    EXPECT_THAT(safeString(ptr), Eq("hello"));
}

TEST_F(StringHelperTest, SafeStringReturnsEmptyWhenNull)
{
    RecordProperty("Description", "safeString returns empty string when pointer is null.");
    EXPECT_THAT(safeString(nullptr), Eq(""));
}

TEST_F(StringHelperTest, ConvertStringVectorReturnsEmptyWhenNull)
{
    RecordProperty("Description", "convertStringVector returns empty vector when pointer is null.");
    auto result = convertStringVector(nullptr);
    EXPECT_THAT(result.empty(), IsTrue());
}

TEST_F(StringHelperTest, ConvertGidVectorReturnsEmptyWhenNull)
{
    RecordProperty("Description", "convertGidVector returns empty vector when pointer is null.");
    auto result = convertGidVector(nullptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->empty(), IsTrue());
}

// ============================================================================
// validateRange typed tests
// ============================================================================

template <typename T>
class ValidateRangeTest : public TypeConverterTestBase
{
};

using ValidateRangeTypes = ::testing::Types<uint16_t, int16_t, uint32_t, int32_t, int64_t>;
TYPED_TEST_SUITE(ValidateRangeTest, ValidateRangeTypes);

TYPED_TEST(ValidateRangeTest, AcceptsMinBoundary)
{
    this->RecordProperty("Description", "The minimum value of the target type is accepted.");

    auto result = validateRange<TypeParam>(static_cast<int64_t>(std::numeric_limits<TypeParam>::min()), "test_field");

    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(*result, Eq(std::numeric_limits<TypeParam>::min()));
}

TYPED_TEST(ValidateRangeTest, AcceptsMaxBoundary)
{
    this->RecordProperty("Description", "The maximum value of the target type is accepted.");

    auto result = validateRange<TypeParam>(static_cast<int64_t>(std::numeric_limits<TypeParam>::max()), "test_field");

    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(*result, Eq(std::numeric_limits<TypeParam>::max()));
}

TYPED_TEST(ValidateRangeTest, AcceptsZero)
{
    this->RecordProperty("Description", "Zero is accepted for all target types.");

    auto result = validateRange<TypeParam>(0, "test_field");

    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(*result, Eq(static_cast<TypeParam>(0)));
}

TYPED_TEST(ValidateRangeTest, RejectsValueAboveMax)
{
    this->RecordProperty("Description", "A value above the target type maximum is rejected.");

    if constexpr (sizeof(TypeParam) == sizeof(int64_t))
    {
        GTEST_SKIP() << "No int64_t value exceeds int64_t max";
    }
    else
    {
        auto result =
            validateRange<TypeParam>(static_cast<int64_t>(std::numeric_limits<TypeParam>::max()) + 1, "test_field");

        ASSERT_THAT(result.has_value(), IsFalse());
        EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
    }
}

TYPED_TEST(ValidateRangeTest, RejectsValueBelowMin)
{
    this->RecordProperty("Description", "A value below the target type minimum is rejected.");

    if constexpr (sizeof(TypeParam) == sizeof(int64_t) && std::is_signed_v<TypeParam>)
    {
        GTEST_SKIP() << "No int64_t value is below int64_t min";
    }
    else
    {
        auto result =
            validateRange<TypeParam>(static_cast<int64_t>(std::numeric_limits<TypeParam>::min()) - 1, "test_field");

        ASSERT_THAT(result.has_value(), IsFalse());
        EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
    }
}

// ============================================================================
// Struct converter tests
// ============================================================================

class ConverterTest : public TypeConverterTestBase
{
  protected:
    SchedulingPriorityRanges priority_ranges_{};
};

TEST_F(ConverterTest, ConvertSwitchRunTargetActionNullReturnsNullopt)
{
    RecordProperty("Description", "convertSwitchRunTargetAction with nullptr returns nullopt.");
    auto result = convertSwitchRunTargetAction(nullptr);
    EXPECT_THAT(result.has_value(), IsFalse());
}

TEST_F(ConverterTest, ConvertSwitchRunTargetActionValid)
{
    RecordProperty("Description", "convertSwitchRunTargetAction returns the Run Target name.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto target = fbb.CreateString("fallback_run_target");
    auto sa = fb::CreateSwitchRunTargetAction(fbb, target);
    fbb.Finish(sa);
    const auto* ptr = ::flatbuffers::GetRoot<fb::SwitchRunTargetAction>(fbb.GetBufferPointer());

    auto result = convertSwitchRunTargetAction(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->run_target, Eq("fallback_run_target"));
}

TEST_F(ConverterTest, ConvertComponentAliveSupervisionNullReturnsDefault)
{
    RecordProperty("Description", "convertComponentAliveSupervision with nullptr returns default-constructed value.");
    auto result = convertComponentAliveSupervision(nullptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->reporting_cycle_ms, Eq(0U));
    EXPECT_THAT(result->failed_cycles_tolerance, Eq(0U));
}

TEST_F(ConverterTest, ConvertComponentAliveSupervisionValid)
{
    RecordProperty("Description", "convertComponentAliveSupervision maps all fields correctly.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto cas = fb::CreateComponentAliveSupervision(
        fbb, 500 /*reporting_cycle_ms*/, 2 /*failed_cycles_tolerance*/, 1 /*min_indications*/, 3 /*max_indications*/);
    fbb.Finish(cas);
    const auto* ptr = ::flatbuffers::GetRoot<fb::ComponentAliveSupervision>(fbb.GetBufferPointer());

    auto result = convertComponentAliveSupervision(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->reporting_cycle_ms, Eq(500U));
    EXPECT_THAT(result->failed_cycles_tolerance, Eq(2U));
    ASSERT_THAT(result->min_indications.has_value(), IsTrue());
    EXPECT_THAT(*result->min_indications, Eq(1U));
    ASSERT_THAT(result->max_indications.has_value(), IsTrue());
    EXPECT_THAT(*result->max_indications, Eq(3U));
}

TEST_F(ConverterTest, ConvertComponentAliveSupervisionMissingReportingCycleReturnsError)
{
    RecordProperty("Description", "Missing reporting_cycle_ms returns InvalidFormat.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto cas = fb::CreateComponentAliveSupervision(
        fbb, ::flatbuffers::nullopt /*reporting_cycle_ms*/, 3 /*failed_cycles_tolerance*/);
    fbb.Finish(cas);
    const auto* ptr = ::flatbuffers::GetRoot<fb::ComponentAliveSupervision>(fbb.GetBufferPointer());

    auto result = convertComponentAliveSupervision(ptr);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertComponentAliveSupervisionMissingToleranceReturnsError)
{
    RecordProperty("Description", "Missing failed_cycles_tolerance returns InvalidFormat.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto cas = fb::CreateComponentAliveSupervision(
        fbb, 1000 /*reporting_cycle_ms*/, ::flatbuffers::nullopt /*failed_cycles_tolerance*/);
    fbb.Finish(cas);
    const auto* ptr = ::flatbuffers::GetRoot<fb::ComponentAliveSupervision>(fbb.GetBufferPointer());

    auto result = convertComponentAliveSupervision(ptr);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertComponentAliveSupervisionBothIndicationsAbsentReturnsError)
{
    RecordProperty("Description", "Both min/max_indications absent returns InvalidFormat.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto cas = fb::CreateComponentAliveSupervision(fbb, 1000 /*reporting_cycle_ms*/, 3 /*failed_cycles_tolerance*/);
    fbb.Finish(cas);
    const auto* ptr = ::flatbuffers::GetRoot<fb::ComponentAliveSupervision>(fbb.GetBufferPointer());

    auto result = convertComponentAliveSupervision(ptr);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertComponentAliveSupervisionOnlyMinIndicationsPresent)
{
    RecordProperty("Description", "Only min_indications set is accepted, max_indications remains nullopt.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto cas = fb::CreateComponentAliveSupervision(
        fbb, 1000 /*reporting_cycle_ms*/, 3 /*failed_cycles_tolerance*/, 2 /*min_indications*/);
    fbb.Finish(cas);
    const auto* ptr = ::flatbuffers::GetRoot<fb::ComponentAliveSupervision>(fbb.GetBufferPointer());

    auto result = convertComponentAliveSupervision(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    ASSERT_THAT(result->min_indications.has_value(), IsTrue());
    EXPECT_THAT(*result->min_indications, Eq(2U));
    EXPECT_THAT(result->max_indications.has_value(), IsFalse());
}

TEST_F(ConverterTest, ConvertComponentAliveSupervisionOnlyMaxIndicationsPresent)
{
    RecordProperty("Description", "Only max_indications set is accepted, min_indications remains nullopt.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto cas = fb::CreateComponentAliveSupervision(
        fbb,
        1000 /*reporting_cycle_ms*/,
        3 /*failed_cycles_tolerance*/,
        ::flatbuffers::nullopt /*min_indications*/,
        5 /*max_indications*/);
    fbb.Finish(cas);
    const auto* ptr = ::flatbuffers::GetRoot<fb::ComponentAliveSupervision>(fbb.GetBufferPointer());

    auto result = convertComponentAliveSupervision(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->min_indications.has_value(), IsFalse());
    ASSERT_THAT(result->max_indications.has_value(), IsTrue());
    EXPECT_THAT(*result->max_indications, Eq(5U));
}

TEST_F(ConverterTest, ConvertComponentPropertiesValid)
{
    RecordProperty("Description", "convertComponentProperties maps depends_on, the ready condition and the role.");
    ::flatbuffers::FlatBufferBuilder fbb;
    ComponentParams params{};
    params.ready_condition = ReadyConditionKind::kRunningReported;
    params.role = fb::Role::StateManager;
    const auto* ptr = buildComponent(fbb, params);

    auto result = convertComponentProperties(ptr->component_properties());
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->depends_on, Eq(std::vector<std::string>{"other"}));
    EXPECT_THAT(result->ready_condition, ::testing::VariantWith<RunningReported>(::testing::_));
    EXPECT_THAT(result->role, Eq(std::optional<Role>{Role::StateManager}));
}

TEST_F(ConverterTest, ConvertComponentPropertiesWithoutRole)
{
    RecordProperty("Description", "convertComponentProperties sets no role if none is configured.");
    ::flatbuffers::FlatBufferBuilder fbb;
    const auto* ptr = buildComponent(fbb, ComponentParams{});

    auto result = convertComponentProperties(ptr->component_properties());
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->role.has_value(), IsFalse());
}

TEST_F(ConverterTest, ConvertComponentPropertiesMissingReadyConditionHasNoReadyCondition)
{
    RecordProperty("Description", "A missing ready condition is converted to no ready condition.");
    ::flatbuffers::FlatBufferBuilder fbb;
    ComponentParams params{};
    params.ready_condition = ReadyConditionKind::kNone;
    const auto* ptr = buildComponent(fbb, params);

    auto result = convertComponentProperties(ptr->component_properties());
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->ready_condition, ::testing::VariantWith<std::monostate>(::testing::_));
}

TEST_F(ConverterTest, ConvertComponentPropertiesInvalidReadyConditionReturnsError)
{
    RecordProperty("Description", "convertComponentProperties propagates an invalid ready condition.");
    ::flatbuffers::FlatBufferBuilder fbb;
    ComponentParams params{};
    params.ready_condition = ReadyConditionKind::kDelay;
    params.delay_ms = 0U;
    const auto* ptr = buildComponent(fbb, params);

    auto result = convertComponentProperties(ptr->component_properties());
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertReadyConditionNullDeath)
{
    RecordProperty("Description", "convertReadyCondition fires an assertion when passed nullptr.");
    EXPECT_DEATH(static_cast<void>(convertReadyCondition(nullptr)), ".*");
}

struct ReadyConditionKindParam
{
    ReadyConditionKind kind;
    std::size_t expected_index;
    const char* name;
};

class ReadyConditionKindTest : public ConverterTest, public ::testing::WithParamInterface<ReadyConditionKindParam>
{
};

TEST_P(ReadyConditionKindTest, ConvertsToMatchingReadyCondition)
{
    RecordProperty("Description", "convertReadyCondition maps each kind of ready condition to its alternative.");
    ::flatbuffers::FlatBufferBuilder fbb;
    const auto* ptr = buildRootReadyCondition(fbb, GetParam().kind);

    auto result = convertReadyCondition(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->index(), Eq(GetParam().expected_index));
    EXPECT_THAT(isCleanExitAllowed(*result), IsFalse());
}

constexpr std::size_t kProcessStartedIndex = 1U;
constexpr std::size_t kRunningReportedIndex = 2U;
constexpr std::size_t kProcessExitedIndex = 3U;
constexpr std::size_t kFileStateIndex = 4U;
constexpr std::size_t kDelayIndex = 5U;
static_assert(std::is_same_v<std::variant_alternative_t<kProcessStartedIndex, ReadyCondition>, ProcessStarted>);
static_assert(std::is_same_v<std::variant_alternative_t<kRunningReportedIndex, ReadyCondition>, RunningReported>);
static_assert(std::is_same_v<std::variant_alternative_t<kProcessExitedIndex, ReadyCondition>, ProcessExited>);
static_assert(std::is_same_v<std::variant_alternative_t<kFileStateIndex, ReadyCondition>, FileState>);
static_assert(std::is_same_v<std::variant_alternative_t<kDelayIndex, ReadyCondition>, Delay>);

INSTANTIATE_TEST_SUITE_P(
    ReadyConditionKinds,
    ReadyConditionKindTest,
    ::testing::Values(
        ReadyConditionKindParam{ReadyConditionKind::kProcessStarted, kProcessStartedIndex, "ProcessStarted"},
        ReadyConditionKindParam{ReadyConditionKind::kRunningReported, kRunningReportedIndex, "RunningReported"},
        ReadyConditionKindParam{ReadyConditionKind::kProcessExited, kProcessExitedIndex, "ProcessExited"},
        ReadyConditionKindParam{ReadyConditionKind::kFileState, kFileStateIndex, "FileState"},
        ReadyConditionKindParam{ReadyConditionKind::kDelay, kDelayIndex, "Delay"}),
    [](const ::testing::TestParamInfo<ReadyConditionKindParam>& param_info) {
        return param_info.param.name;
    });

class CleanExitAllowedTest : public ConverterTest, public ::testing::WithParamInterface<ReadyConditionKindParam>
{
};

TEST_P(CleanExitAllowedTest, IsMapped)
{
    RecordProperty("Description", "convertReadyCondition maps clean_exit_allowed of each ready condition that has it.");
    RecordProperty("PartiallyVerifies", "comp_req__launch_man__rc_clean_exit");
    ::flatbuffers::FlatBufferBuilder fbb;
    const auto* ptr = buildRootReadyCondition(fbb, GetParam().kind, 500U, true /*clean_exit_allowed*/);

    auto result = convertReadyCondition(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->index(), Eq(GetParam().expected_index));
    EXPECT_THAT(isCleanExitAllowed(*result), IsTrue());
}

INSTANTIATE_TEST_SUITE_P(
    ReadyConditionKinds,
    CleanExitAllowedTest,
    ::testing::Values(
        ReadyConditionKindParam{ReadyConditionKind::kProcessStarted, kProcessStartedIndex, "ProcessStarted"},
        ReadyConditionKindParam{ReadyConditionKind::kRunningReported, kRunningReportedIndex, "RunningReported"},
        ReadyConditionKindParam{ReadyConditionKind::kFileState, kFileStateIndex, "FileState"},
        ReadyConditionKindParam{ReadyConditionKind::kDelay, kDelayIndex, "Delay"}),
    [](const ::testing::TestParamInfo<ReadyConditionKindParam>& param_info) {
        return param_info.param.name;
    });

TEST_F(ConverterTest, ConvertReadyConditionWithFileState)
{
    RecordProperty("Description", "convertReadyCondition maps file_state correctly.");
    ::flatbuffers::FlatBufferBuilder fbb;
    const auto* ptr = buildRootReadyCondition(fbb, ReadyConditionKind::kFileState);

    auto result = convertReadyCondition(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(*result, ::testing::VariantWith<FileState>(::testing::Field(&FileState::file_path, Eq("/tmp/ready"))));
}

TEST_F(ConverterTest, ConvertReadyConditionWithNoneSetReturnsError)
{
    RecordProperty("Description", "convertReadyCondition returns InvalidFormat if no ready condition is set.");
    ::flatbuffers::FlatBufferBuilder fbb;
    fbb.Finish(fb::CreateReadyCondition(fbb));
    const auto* ptr = ::flatbuffers::GetRoot<fb::ReadyCondition>(fbb.GetBufferPointer());

    auto result = convertReadyCondition(ptr);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertReadyConditionWithTwoSetReturnsError)
{
    RecordProperty("Description", "convertReadyCondition returns InvalidFormat if more than one is set.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto fs = fb::CreateFileStateDirect(fbb, "/tmp/ready", fb::FileExistenceState::Exists, 10 /*polling_interval_ms*/);
    auto rc =
        fb::CreateReadyCondition(fbb, fb::CreateProcessStarted(fbb), 0 /*running_reported*/, 0 /*process_exited*/, fs);
    fbb.Finish(rc);
    const auto* ptr = ::flatbuffers::GetRoot<fb::ReadyCondition>(fbb.GetBufferPointer());

    auto result = convertReadyCondition(ptr);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertReadyConditionWithMissingPollingIntervalReturnsError)
{
    RecordProperty(
        "Description", "convertReadyCondition propagates a missing FileState::polling_interval_ms as InvalidFormat.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto fs = fb::CreateFileStateDirect(fbb, "/tmp/ready", fb::FileExistenceState::Exists);
    auto rc = fb::CreateReadyCondition(fbb, 0 /*process_started*/, 0 /*running_reported*/, 0 /*process_exited*/, fs);
    fbb.Finish(rc);
    const auto* ptr = ::flatbuffers::GetRoot<fb::ReadyCondition>(fbb.GetBufferPointer());

    auto result = convertReadyCondition(ptr);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertReadyConditionWithDelay)
{
    RecordProperty("Description", "convertReadyCondition maps delay_ms correctly.");
    ::flatbuffers::FlatBufferBuilder fbb;
    const auto* ptr = buildRootReadyCondition(fbb, ReadyConditionKind::kDelay, 500U);

    auto result = convertReadyCondition(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(
        *result, ::testing::VariantWith<Delay>(::testing::Field(&Delay::delay, Eq(std::chrono::milliseconds{500}))));
}

TEST_F(ConverterTest, ConvertReadyConditionWithZeroDelayReturnsError)
{
    RecordProperty("Description", "convertReadyCondition with delay_ms of 0 returns InvalidFormat.");
    ::flatbuffers::FlatBufferBuilder fbb;
    const auto* ptr = buildRootReadyCondition(fbb, ReadyConditionKind::kDelay, 0U);

    auto result = convertReadyCondition(ptr);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertReadyConditionWithMissingDelayReturnsError)
{
    RecordProperty("Description", "convertReadyCondition with a delay without delay_ms returns InvalidFormat.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto rc = fb::CreateReadyCondition(
        fbb,
        0 /*process_started*/,
        0 /*running_reported*/,
        0 /*process_exited*/,
        0 /*file_state*/,
        fb::CreateDelay(fbb));
    fbb.Finish(rc);
    const auto* ptr = ::flatbuffers::GetRoot<fb::ReadyCondition>(fbb.GetBufferPointer());

    auto result = convertReadyCondition(ptr);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertFileExistenceStateMapsDeath)
{
    RecordProperty("Description", "convertFileExistenceState Fires an assertion if an undefined enum is given.");
    EXPECT_DEATH(
        static_cast<void>(convertFileExistenceState(
            static_cast<fb::FileExistenceState>(static_cast<int>(fb::FileExistenceState::MAX) + 1))),
        ".*");
}

TEST_F(ConverterTest, ConvertFileExistenceStateMapsBothValues)
{
    RecordProperty("Description", "convertFileExistenceState maps both enum values correctly.");
    EXPECT_THAT(convertFileExistenceState(fb::FileExistenceState::Exists), Eq(FileExistenceState::Exists));
    EXPECT_THAT(convertFileExistenceState(fb::FileExistenceState::NotExisting), Eq(FileExistenceState::NotExisting));
}

TEST_F(ConverterTest, ConvertFileStateValid)
{
    RecordProperty(
        "Description", "convertFileState maps file_path, an explicit state and polling_interval_ms correctly.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto fs =
        fb::CreateFileStateDirect(fbb, "/tmp/ready", fb::FileExistenceState::NotExisting, 300 /*polling_interval_ms*/);
    fbb.Finish(fs);
    const auto* ptr = ::flatbuffers::GetRoot<fb::FileState>(fbb.GetBufferPointer());

    auto result = convertFileState(*ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->file_path, Eq("/tmp/ready"));
    EXPECT_THAT(result->state, Eq(FileExistenceState::NotExisting));
    EXPECT_THAT(result->polling_interval, Eq(std::chrono::milliseconds{300}));
}

TEST_F(ConverterTest, ConvertFileStateDefaultsToExists)
{
    RecordProperty("Description", "convertFileState defaults state to Exists if it is not set.");
    ::flatbuffers::FlatBufferBuilder fbb;
    // state is omitted from the buffer since it matches the schema default
    auto fs = fb::CreateFileStateDirect(fbb, "/tmp/ready", fb::FileExistenceState::Exists, 10 /*polling_interval_ms*/);
    fbb.Finish(fs);
    const auto* ptr = ::flatbuffers::GetRoot<fb::FileState>(fbb.GetBufferPointer());

    auto result = convertFileState(*ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->state, Eq(FileExistenceState::Exists));
    EXPECT_THAT(result->polling_interval, Eq(std::chrono::milliseconds{10}));
}

TEST_F(ConverterTest, ConvertFileStateWithoutPollingIntervalReturnsError)
{
    RecordProperty(
        "Description",
        "convertFileState returns InvalidFormat if polling_interval_ms is not configured, as the configuration "
        "script always defaults it.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto fs = fb::CreateFileStateDirect(fbb, "/tmp/ready");
    fbb.Finish(fs);
    const auto* ptr = ::flatbuffers::GetRoot<fb::FileState>(fbb.GetBufferPointer());

    auto result = convertFileState(*ptr);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertSandboxValid)
{
    RecordProperty("Description", "convertSandbox maps all fields including optional ones.");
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

    fbb.Finish(sandbox);
    const auto* ptr = ::flatbuffers::GetRoot<fb::Sandbox>(fbb.GetBufferPointer());

    auto result = convertSandbox(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->uid, Eq(1000U));
    EXPECT_THAT(result->gid, Eq(1000U));
    EXPECT_THAT(result->supplementary_group_ids, Eq(std::vector<gid_t>{100, 200}));
    ASSERT_THAT(result->security_policy.has_value(), IsTrue());
    EXPECT_THAT(result->security_policy.value(), Eq("strict"));
    EXPECT_THAT(result->scheduling_policy, Eq(SCHED_FIFO));
    EXPECT_THAT(result->scheduling_priority, Eq(50));
    ASSERT_THAT(result->rlimits.size(), Eq(2U));
    EXPECT_THAT(result->rlimits[0].resource, Eq(RLIMIT_AS));
    EXPECT_THAT(result->rlimits[0].limit.rlim_cur, Eq(4096U));
    EXPECT_THAT(result->rlimits[0].limit.rlim_max, Eq(4096U));
    EXPECT_THAT(result->rlimits[1].resource, Eq(RLIMIT_CPU));
    EXPECT_THAT(result->rlimits[1].limit.rlim_cur, Eq(80U));
    EXPECT_THAT(result->rlimits[1].limit.rlim_max, Eq(RLIM_INFINITY));
    ASSERT_THAT(result->affinity_mask.has_value(), IsTrue());
    EXPECT_THAT(result->affinity_mask.value(), Eq(3U));
    ASSERT_THAT(result->umask.has_value(), IsTrue());
    EXPECT_THAT(result->umask.value(), Eq(63U));
}

TEST_F(ConverterTest, ConvertSandboxNoRlimitsYieldsEmptyVector)
{
    RecordProperty("Description", "A Sandbox without a configured rlimits vector converts to an empty vector.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto sandbox = buildDefaultSandbox(fbb);
    fbb.Finish(sandbox);
    const auto* ptr = ::flatbuffers::GetRoot<fb::Sandbox>(fbb.GetBufferPointer());

    auto result = convertSandbox(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->rlimits, ::testing::IsEmpty());
}

TEST_F(ConverterTest, ConvertSandboxWithoutAffinityMaskHasNoValue)
{
    RecordProperty("Description", "Sandbox without affinity_mask configured leaves it as std::nullopt.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto sandbox = buildDefaultSandbox(fbb);
    fbb.Finish(sandbox);
    const auto* ptr = ::flatbuffers::GetRoot<fb::Sandbox>(fbb.GetBufferPointer());

    auto result = convertSandbox(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->affinity_mask.has_value(), IsFalse());
}

TEST_F(ConverterTest, ConvertSandboxWithoutUmaskHasNoValue)
{
    RecordProperty("Description", "Sandbox without umask configured leaves it as std::nullopt.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto sandbox = buildDefaultSandbox(fbb);
    fbb.Finish(sandbox);
    const auto* ptr = ::flatbuffers::GetRoot<fb::Sandbox>(fbb.GetBufferPointer());

    auto result = convertSandbox(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->umask.has_value(), IsFalse());
}

TEST_F(ConverterTest, ConvertSandboxUmaskOutOfRangeReturnsInvalidFormat)
{
    RecordProperty("Description", "Sandbox with a umask above 0777 returns InvalidFormat.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto sandbox = fb::CreateSandbox(
        fbb,
        1000 /*uid*/,
        1000 /*gid*/,
        0 /*supplementary_group_ids*/,
        0 /*security_policy*/,
        fb::SchedulingPolicy::OTHER,
        0 /*scheduling_priority*/,
        0 /*rlimits*/,
        ::flatbuffers::nullopt /*affinity_mask*/,
        512 /*umask, 01000 in octal*/);
    fbb.Finish(sandbox);
    const auto* ptr = ::flatbuffers::GetRoot<fb::Sandbox>(fbb.GetBufferPointer());

    auto result = convertSandbox(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

// ============================================================================
// RlimitResource / Rlimit conversion tests
// ============================================================================

TEST_F(ConverterTest, ToPlatformResourceConvertsRlimitConstants)
{
    RecordProperty(
        "Description",
        "Verify that the conversion from flatbuffer RlimitResource to platform-specific RLIMIT_* constants works "
        "correctly.");

    const auto expectResource = [](fb::RlimitResource fb_resource, int expected_platform_value) {
        EXPECT_THAT(toPlatformResource(fb_resource), Eq(expected_platform_value));
    };

    expectResource(fb::RlimitResource::POSIX_RLIMIT_AS, RLIMIT_AS);
    expectResource(fb::RlimitResource::POSIX_RLIMIT_CORE, RLIMIT_CORE);
    expectResource(fb::RlimitResource::POSIX_RLIMIT_CPU, RLIMIT_CPU);
    expectResource(fb::RlimitResource::POSIX_RLIMIT_DATA, RLIMIT_DATA);
    expectResource(fb::RlimitResource::POSIX_RLIMIT_FSIZE, RLIMIT_FSIZE);
    expectResource(fb::RlimitResource::POSIX_RLIMIT_NOFILE, RLIMIT_NOFILE);
    expectResource(fb::RlimitResource::POSIX_RLIMIT_STACK, RLIMIT_STACK);
}

TEST_F(ConverterTest, ToPlatformResourceUnknownEnumeratorDies)
{
    RecordProperty(
        "Description",
        "A resource selector this loader does not know hits an unreachable assert and terminates the process.");

    EXPECT_DEATH(static_cast<void>(toPlatformResource(static_cast<fb::RlimitResource>(99))), ".*");
}

TEST_F(ConverterTest, ConvertRlimitsUnlimitedSentinelResolvedToRlimInfinity)
{
    RecordProperty(
        "Description",
        "The 0xFFFFFFFFFFFFFFFF 'unlimited' sentinel is resolved to this platform's RLIM_INFINITY while "
        "loading the config, so the result can be passed directly to setrlimit() with no further translation.");
    ::flatbuffers::FlatBufferBuilder fbb;
    constexpr std::uint64_t kSentinel = std::numeric_limits<std::uint64_t>::max();
    auto rlimit = fb::CreateRlimit(fbb, fb::RlimitResource::POSIX_RLIMIT_STACK, kSentinel, kSentinel);
    auto vec = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Rlimit>>{rlimit});
    fbb.Finish(vec);
    const auto* ptr =
        ::flatbuffers::GetRoot<::flatbuffers::Vector<::flatbuffers::Offset<fb::Rlimit>>>(fbb.GetBufferPointer());

    auto result = convertRlimits(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    ASSERT_THAT(result->size(), Eq(1U));
    EXPECT_THAT((*result)[0].resource, Eq(RLIMIT_STACK));
    EXPECT_THAT((*result)[0].limit.rlim_cur, Eq(RLIM_INFINITY));
    EXPECT_THAT((*result)[0].limit.rlim_max, Eq(RLIM_INFINITY));
}

TEST_F(ConverterTest, ConvertRlimitsNullVectorYieldsEmptyVector)
{
    RecordProperty("Description", "convertRlimits(nullptr) returns an empty vector.");
    auto result = convertRlimits(nullptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(*result, ::testing::IsEmpty());
}

TEST_F(ConverterTest, ConvertSandboxMissingUidReturnsError)
{
    RecordProperty("Description", "Sandbox without uid returns InvalidFormat.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto sandbox = fb::CreateSandbox(
        fbb,
        ::flatbuffers::nullopt /*uid*/,
        0 /*gid*/,
        0 /*supplementary_group_ids*/,
        0 /*security_policy*/,
        fb::SchedulingPolicy::OTHER,
        0 /*scheduling_priority*/);
    fbb.Finish(sandbox);
    const auto* ptr = ::flatbuffers::GetRoot<fb::Sandbox>(fbb.GetBufferPointer());

    auto result = convertSandbox(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertSandboxMissingGidReturnsError)
{
    RecordProperty("Description", "Sandbox without gid returns InvalidFormat.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto sandbox = fb::CreateSandbox(
        fbb,
        0 /*uid*/,
        ::flatbuffers::nullopt /*gid*/,
        0 /*supplementary_group_ids*/,
        0 /*security_policy*/,
        fb::SchedulingPolicy::OTHER,
        0 /*scheduling_priority*/);
    fbb.Finish(sandbox);
    const auto* ptr = ::flatbuffers::GetRoot<fb::Sandbox>(fbb.GetBufferPointer());

    auto result = convertSandbox(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertSandboxMissingSchedulingPolicyReturnsError)
{
    RecordProperty("Description", "Sandbox without scheduling_policy returns InvalidFormat.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto sandbox = fb::CreateSandbox(
        fbb,
        0 /*uid*/,
        0 /*gid*/,
        0 /*supplementary_group_ids*/,
        0 /*security_policy*/,
        ::flatbuffers::nullopt /*scheduling_policy*/,
        0 /*scheduling_priority*/);
    fbb.Finish(sandbox);
    const auto* ptr = ::flatbuffers::GetRoot<fb::Sandbox>(fbb.GetBufferPointer());

    auto result = convertSandbox(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertSandboxMissingSchedulingPriorityReturnsError)
{
    RecordProperty("Description", "Sandbox without scheduling_priority returns InvalidFormat.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto sandbox = fb::CreateSandbox(
        fbb,
        0 /*uid*/,
        0 /*gid*/,
        0 /*supplementary_group_ids*/,
        0 /*security_policy*/,
        fb::SchedulingPolicy::OTHER,
        ::flatbuffers::nullopt /*scheduling_priority*/);
    fbb.Finish(sandbox);
    const auto* ptr = ::flatbuffers::GetRoot<fb::Sandbox>(fbb.GetBufferPointer());

    auto result = convertSandbox(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

struct SchedulingPriorityClampTestParam
{
    fb::SchedulingPolicy fb_policy;
    int32_t posix_policy;
    int32_t configured_priority;
    bool expect_max;  ///< true: expect the maximum of the policy, false: expect the minimum
    const char* name;
};

class ConvertSandboxSchedulingPriorityClampTest : public ::testing::TestWithParam<SchedulingPriorityClampTestParam>
{
  protected:
    SchedulingPriorityRanges priority_ranges_{};
};

TEST_P(ConvertSandboxSchedulingPriorityClampTest, PriorityOutOfRangeIsClamped)
{
    RecordProperty(
        "Description", "A scheduling priority outside the range of the policy is clamped to the nearest valid value.");
    const auto& param = GetParam();
    ::flatbuffers::FlatBufferBuilder fbb;
    auto sandbox = fb::CreateSandbox(
        fbb,
        0 /*uid*/,
        0 /*gid*/,
        0 /*supplementary_group_ids*/,
        0 /*security_policy*/,
        param.fb_policy,
        param.configured_priority);
    fbb.Finish(sandbox);
    const auto* ptr = ::flatbuffers::GetRoot<fb::Sandbox>(fbb.GetBufferPointer());

    auto result = convertSandbox(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsTrue());
    const int32_t expected =
        param.expect_max ? sched_get_priority_max(param.posix_policy) : sched_get_priority_min(param.posix_policy);
    EXPECT_THAT(result->scheduling_priority, Eq(expected));
}

INSTANTIATE_TEST_SUITE_P(
    ConverterTest,
    ConvertSandboxSchedulingPriorityClampTest,
    ::testing::Values(
        SchedulingPriorityClampTestParam{fb::SchedulingPolicy::FIFO, SCHED_FIFO, 1000, true, "FifoAboveMax"},
        SchedulingPriorityClampTestParam{fb::SchedulingPolicy::FIFO, SCHED_FIFO, -10, false, "FifoBelowMin"},
        SchedulingPriorityClampTestParam{fb::SchedulingPolicy::RR, SCHED_RR, 1000, true, "RrAboveMax"},
        SchedulingPriorityClampTestParam{fb::SchedulingPolicy::OTHER, SCHED_OTHER, 1000, true, "OtherAboveMax"},
        SchedulingPriorityClampTestParam{fb::SchedulingPolicy::OTHER, SCHED_OTHER, -10, false, "OtherBelowMin"}),
    [](const ::testing::TestParamInfo<SchedulingPriorityClampTestParam>& param_info) {
        return std::string{param_info.param.name};
    });

TEST_F(ConverterTest, ConvertSandboxSchedulingPriorityInRangeIsKept)
{
    RecordProperty("Description", "A scheduling priority inside the range of the policy is not changed.");
    ::flatbuffers::FlatBufferBuilder fbb;
    const int32_t priority = sched_get_priority_min(SCHED_FIFO) + 1;
    auto sandbox = fb::CreateSandbox(
        fbb,
        0 /*uid*/,
        0 /*gid*/,
        0 /*supplementary_group_ids*/,
        0 /*security_policy*/,
        fb::SchedulingPolicy::FIFO,
        priority);
    fbb.Finish(sandbox);
    const auto* ptr = ::flatbuffers::GetRoot<fb::Sandbox>(fbb.GetBufferPointer());

    auto result = convertSandbox(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->scheduling_priority, Eq(priority));
}

TEST_F(ConverterTest, ConvertSandboxStoresPriorityRangeOfPolicy)
{
    RecordProperty(
        "Description", "The priority range of a newly encountered scheduling policy is read from the OS and stored.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto sandbox = fb::CreateSandbox(
        fbb,
        0 /*uid*/,
        0 /*gid*/,
        0 /*supplementary_group_ids*/,
        0 /*security_policy*/,
        fb::SchedulingPolicy::FIFO,
        sched_get_priority_min(SCHED_FIFO));
    fbb.Finish(sandbox);
    const auto* ptr = ::flatbuffers::GetRoot<fb::Sandbox>(fbb.GetBufferPointer());

    auto result = convertSandbox(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsTrue());
    ASSERT_THAT(priority_ranges_.size(), Eq(1U));
    ASSERT_THAT(priority_ranges_.count(SCHED_FIFO), Eq(1U));
    EXPECT_THAT(priority_ranges_.at(SCHED_FIFO).min, Eq(sched_get_priority_min(SCHED_FIFO)));
    EXPECT_THAT(priority_ranges_.at(SCHED_FIFO).max, Eq(sched_get_priority_max(SCHED_FIFO)));
}

TEST_F(ConverterTest, ConvertSandboxUsesStoredPriorityRange)
{
    RecordProperty(
        "Description",
        "For an already encountered scheduling policy, the stored priority range is used instead of asking the OS.");
    // A range that differs from the one of the OS, so the result shows which range was used.
    const SchedulingPriorityRange stored_range{
        sched_get_priority_min(SCHED_FIFO) + 1, sched_get_priority_min(SCHED_FIFO) + 2};
    priority_ranges_.emplace(SCHED_FIFO, stored_range);
    ::flatbuffers::FlatBufferBuilder fbb;
    auto sandbox = fb::CreateSandbox(
        fbb,
        0 /*uid*/,
        0 /*gid*/,
        0 /*supplementary_group_ids*/,
        0 /*security_policy*/,
        fb::SchedulingPolicy::FIFO,
        sched_get_priority_max(SCHED_FIFO));
    fbb.Finish(sandbox);
    const auto* ptr = ::flatbuffers::GetRoot<fb::Sandbox>(fbb.GetBufferPointer());

    auto result = convertSandbox(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->scheduling_priority, Eq(stored_range.max));
    EXPECT_THAT(priority_ranges_.size(), Eq(1U));
}

TEST_F(ConverterTest, ConvertSandboxUidOutOfRangeReturnsError)
{
    RecordProperty("Description", "Sandbox uid exceeding uid_t range returns InvalidFormat.");

    ::flatbuffers::FlatBufferBuilder fbb;
    auto sandbox = fb::CreateSandbox(
        fbb,
        std::numeric_limits<int64_t>::max() /*uid*/,
        1000 /*gid*/,
        0 /*supplementary_group_ids*/,
        0 /*security_policy*/,
        fb::SchedulingPolicy::OTHER,
        0 /*scheduling_priority*/);
    fbb.Finish(sandbox);
    const auto* ptr = ::flatbuffers::GetRoot<fb::Sandbox>(fbb.GetBufferPointer());

    auto result = convertSandbox(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertSandboxSupplementaryGidOutOfRangeReturnsError)
{
    RecordProperty("Description", "Supplementary gid exceeding gid_t range returns InvalidFormat.");

    ::flatbuffers::FlatBufferBuilder fbb;
    auto supp_gids = fbb.CreateVector(std::vector<int64_t>{100, std::numeric_limits<int64_t>::max()});
    auto sandbox = fb::CreateSandbox(
        fbb,
        1000 /*uid*/,
        1000 /*gid*/,
        supp_gids,
        0 /*security_policy*/,
        fb::SchedulingPolicy::OTHER,
        0 /*scheduling_priority*/);
    fbb.Finish(sandbox);
    const auto* ptr = ::flatbuffers::GetRoot<fb::Sandbox>(fbb.GetBufferPointer());

    auto result = convertSandbox(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertRecoveryActionNullReturnsNullopt)
{
    RecordProperty("Description", "convertRecoveryAction with nullptr returns nullopt.");
    auto result = convertRecoveryAction(nullptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->has_value(), IsFalse());
}

TEST_F(ConverterTest, ConvertRecoveryActionSwitchRunTarget)
{
    RecordProperty("Description", "convertRecoveryAction maps switch_run_target to SwitchRunTargetAction.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto target = fbb.CreateString("SafeState");
    auto switch_action = fb::CreateSwitchRunTargetAction(fbb, target);
    auto ra = fb::CreateRecoveryAction(fbb, switch_action, 0 /*restart*/);
    fbb.Finish(ra);
    const auto* ptr = ::flatbuffers::GetRoot<fb::RecoveryAction>(fbb.GetBufferPointer());

    auto result = convertRecoveryAction(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    ASSERT_THAT(result->has_value(), IsTrue());
    ASSERT_THAT(std::holds_alternative<SwitchRunTargetAction>(**result), IsTrue());
    EXPECT_THAT(std::get<SwitchRunTargetAction>(**result).run_target, Eq("SafeState"));
}

TEST_F(ConverterTest, ConvertRecoveryActionRestart)
{
    RecordProperty("Description", "convertRecoveryAction maps restart to RestartAction.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto restart = fb::CreateRestartAction(fbb);
    auto ra = fb::CreateRecoveryAction(fbb, 0 /*switch_run_target*/, restart);
    fbb.Finish(ra);
    const auto* ptr = ::flatbuffers::GetRoot<fb::RecoveryAction>(fbb.GetBufferPointer());

    auto result = convertRecoveryAction(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    ASSERT_THAT(result->has_value(), IsTrue());
    EXPECT_THAT(std::holds_alternative<RestartAction>(**result), IsTrue());
}

TEST_F(ConverterTest, ConvertRecoveryActionBothSetReturnsError)
{
    RecordProperty("Description", "convertRecoveryAction with both alternatives set returns InvalidFormat.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto target = fbb.CreateString("SafeState");
    auto switch_action = fb::CreateSwitchRunTargetAction(fbb, target);
    auto restart = fb::CreateRestartAction(fbb);
    auto ra = fb::CreateRecoveryAction(fbb, switch_action, restart);
    fbb.Finish(ra);
    const auto* ptr = ::flatbuffers::GetRoot<fb::RecoveryAction>(fbb.GetBufferPointer());

    auto result = convertRecoveryAction(ptr);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertRecoveryActionNoneSetReturnsError)
{
    RecordProperty("Description", "convertRecoveryAction with no alternative set returns InvalidFormat.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto ra = fb::CreateRecoveryAction(fbb, 0 /*switch_run_target*/, 0 /*restart*/);
    fbb.Finish(ra);
    const auto* ptr = ::flatbuffers::GetRoot<fb::RecoveryAction>(fbb.GetBufferPointer());

    auto result = convertRecoveryAction(ptr);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertDeploymentConfigRestartRecoveryAction)
{
    RecordProperty("Description", "convertDeploymentConfig maps a restart recovery action to RestartAction.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto bin_dir = fbb.CreateString("/opt/bin");
    auto work_dir = fbb.CreateString("/tmp");
    auto sandbox = buildDefaultSandbox(fbb);
    auto restart = fb::CreateRestartAction(fbb);
    auto ra = fb::CreateRecoveryAction(fbb, 0 /*switch_run_target*/, restart);
    auto deploy = fb::CreateDeploymentConfig(
        fbb,
        1500 /*ready_timeout_ms*/,
        2500 /*shutdown_timeout_ms*/,
        0 /*environmental_variables*/,
        bin_dir,
        work_dir,
        3 /*activation_attempts*/,
        100 /*activation_retry_delay_ms*/,
        ra,
        sandbox);
    fbb.Finish(deploy);
    const auto* ptr = ::flatbuffers::GetRoot<fb::DeploymentConfig>(fbb.GetBufferPointer());

    auto result = convertDeploymentConfig(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    ASSERT_THAT(result->recovery_action.has_value(), IsTrue());
    ASSERT_THAT(std::holds_alternative<RestartAction>(*result->recovery_action), IsTrue());
    EXPECT_THAT(result->activation_attempts, Eq(3U));
    EXPECT_THAT(result->activation_retry_delay_ms, Eq(100U));
}

TEST_F(ConverterTest, ConvertDeploymentConfigSwitchRunTargetRecoveryAction)
{
    RecordProperty("Description", "convertDeploymentConfig maps a switch_run_target recovery action.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto bin_dir = fbb.CreateString("/opt/bin");
    auto work_dir = fbb.CreateString("/tmp");
    auto sandbox = buildDefaultSandbox(fbb);
    auto target = fbb.CreateString("SafeState");
    auto switch_action = fb::CreateSwitchRunTargetAction(fbb, target);
    auto ra = fb::CreateRecoveryAction(fbb, switch_action, 0 /*restart*/);
    auto deploy = fb::CreateDeploymentConfig(
        fbb,
        1500 /*ready_timeout_ms*/,
        2500 /*shutdown_timeout_ms*/,
        0 /*environmental_variables*/,
        bin_dir,
        work_dir,
        1 /*activation_attempts*/,
        0 /*activation_retry_delay_ms*/,
        ra,
        sandbox);
    fbb.Finish(deploy);
    const auto* ptr = ::flatbuffers::GetRoot<fb::DeploymentConfig>(fbb.GetBufferPointer());

    auto result = convertDeploymentConfig(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    ASSERT_THAT(result->recovery_action.has_value(), IsTrue());
    ASSERT_THAT(std::holds_alternative<SwitchRunTargetAction>(*result->recovery_action), IsTrue());
    EXPECT_THAT(std::get<SwitchRunTargetAction>(*result->recovery_action).run_target, Eq("SafeState"));
}

TEST_F(ConverterTest, ConvertDeploymentConfigValid)
{
    RecordProperty("Description", "convertDeploymentConfig maps the settings which apply to every component.");
    ::flatbuffers::FlatBufferBuilder fbb;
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
    fbb.Finish(deploy);
    const auto* ptr = ::flatbuffers::GetRoot<fb::DeploymentConfig>(fbb.GetBufferPointer());

    auto result = convertDeploymentConfig(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->ready_timeout_ms, Eq(1500U));
    EXPECT_THAT(result->activation_attempts, Eq(1U));
    EXPECT_THAT(result->recovery_action.has_value(), IsFalse());
}

TEST_F(ConverterTest, ConvertDeploymentConfigActivationAttemptsCarriedThrough)
{
    RecordProperty("Description", "convertDeploymentConfig carries a non-default activation_attempts through.");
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
    fbb.Finish(deploy);
    const auto* ptr = ::flatbuffers::GetRoot<fb::DeploymentConfig>(fbb.GetBufferPointer());

    auto result = convertDeploymentConfig(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->activation_attempts, Eq(3U));
}

TEST_F(ConverterTest, ConvertDeploymentConfigZeroActivationAttemptsReturnsError)
{
    RecordProperty(
        "Description", "activation_attempts of 0 returns InvalidFormat, since at least one attempt is required.");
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
        0 /*activation_attempts*/,
        0 /*activation_retry_delay_ms*/,
        0 /*recovery_action*/,
        sandbox);
    fbb.Finish(deploy);
    const auto* ptr = ::flatbuffers::GetRoot<fb::DeploymentConfig>(fbb.GetBufferPointer());

    auto result = convertDeploymentConfig(ptr);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertDeploymentConfigMissingActivationAttemptsReturnsError)
{
    RecordProperty("Description", "Missing activation_attempts returns InvalidFormat.");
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
        ::flatbuffers::nullopt /*activation_attempts*/,
        0 /*activation_retry_delay_ms*/,
        0 /*recovery_action*/,
        sandbox);
    fbb.Finish(deploy);
    const auto* ptr = ::flatbuffers::GetRoot<fb::DeploymentConfig>(fbb.GetBufferPointer());

    auto result = convertDeploymentConfig(ptr);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertDeploymentConfigActivationRetryDelayCarriedThrough)
{
    RecordProperty("Description", "convertDeploymentConfig carries a non-zero activation_retry_delay_ms through.");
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
        1 /*activation_attempts*/,
        250 /*activation_retry_delay_ms*/,
        0 /*recovery_action*/,
        sandbox);
    fbb.Finish(deploy);
    const auto* ptr = ::flatbuffers::GetRoot<fb::DeploymentConfig>(fbb.GetBufferPointer());

    auto result = convertDeploymentConfig(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->activation_retry_delay_ms, Eq(250U));
}

TEST_F(ConverterTest, ConvertDeploymentConfigMissingActivationRetryDelayReturnsError)
{
    RecordProperty("Description", "Missing activation_retry_delay_ms returns InvalidFormat.");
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
        1 /*activation_attempts*/,
        ::flatbuffers::nullopt /*activation_retry_delay_ms*/,
        0 /*recovery_action*/,
        sandbox);
    fbb.Finish(deploy);
    const auto* ptr = ::flatbuffers::GetRoot<fb::DeploymentConfig>(fbb.GetBufferPointer());

    auto result = convertDeploymentConfig(ptr);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertDeploymentConfigMissingReadyTimeoutReturnsError)
{
    RecordProperty("Description", "Missing ready_timeout_ms returns InvalidFormat.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto bin_dir = fbb.CreateString("/opt");
    auto work_dir = fbb.CreateString("/tmp");
    auto sandbox = buildDefaultSandbox(fbb);
    auto deploy = fb::CreateDeploymentConfig(
        fbb,
        ::flatbuffers::nullopt /*ready_timeout_ms*/,
        1000 /*shutdown_timeout_ms*/,
        0 /*environmental_variables*/,
        bin_dir,
        work_dir,
        1 /*activation_attempts*/,
        0 /*activation_retry_delay_ms*/,
        0 /*recovery_action*/,
        sandbox);
    fbb.Finish(deploy);
    const auto* ptr = ::flatbuffers::GetRoot<fb::DeploymentConfig>(fbb.GetBufferPointer());

    auto result = convertDeploymentConfig(ptr);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertProcessConfigValid)
{
    RecordProperty("Description", "convertProcessConfig collects the process settings from both sections.");
    ::flatbuffers::FlatBufferBuilder fbb;
    const auto* ptr = buildComponent(fbb, ComponentParams{});

    auto result = convertProcessConfig(ptr->component_properties(), ptr->deployment_config(), priority_ranges_);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->process_command.executablePath(), Eq("/opt/bin/my_binary"));
    EXPECT_THAT(result->process_command.arguments(), Eq(std::vector<std::string>{"--flag"}));
    EXPECT_THAT(result->working_dir, Eq("/tmp"));
    EXPECT_THAT(result->shutdown_timeout_ms, Eq(2500U));
    EXPECT_THAT(result->alive_supervision.has_value(), IsFalse());
}

TEST_F(ConverterTest, ConvertProcessConfigWithAliveSupervisionIsSupervised)
{
    RecordProperty("Description", "A process is supervised if and only if alive_supervision is configured.");
    ::flatbuffers::FlatBufferBuilder fbb;
    ComponentParams params{};
    params.with_alive_supervision = true;
    const auto* ptr = buildComponent(fbb, params);

    auto result = convertProcessConfig(ptr->component_properties(), ptr->deployment_config(), priority_ranges_);
    ASSERT_THAT(result.has_value(), IsTrue());
    ASSERT_THAT(result->alive_supervision.has_value(), IsTrue());
    EXPECT_THAT(result->alive_supervision->reporting_cycle_ms, Eq(500U));
}

struct MissingProcessSettingParam
{
    ::flatbuffers::Optional<uint32_t> shutdown_timeout_ms;
    bool with_bin_dir;
    bool with_working_dir;
    bool with_sandbox;
    const char* name;
};

class MissingProcessSettingTest : public ConverterTest, public ::testing::WithParamInterface<MissingProcessSettingParam>
{
};

TEST_P(MissingProcessSettingTest, ReturnsError)
{
    RecordProperty("Description", "convertProcessConfig returns InvalidFormat if a setting of the process is missing.");
    ::flatbuffers::FlatBufferBuilder fbb;
    ComponentParams params{};
    params.shutdown_timeout_ms = GetParam().shutdown_timeout_ms;
    params.with_bin_dir = GetParam().with_bin_dir;
    params.with_working_dir = GetParam().with_working_dir;
    params.with_sandbox = GetParam().with_sandbox;
    const auto* ptr = buildComponent(fbb, params);

    auto result = convertProcessConfig(ptr->component_properties(), ptr->deployment_config(), priority_ranges_);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

INSTANTIATE_TEST_SUITE_P(
    ProcessSettings,
    MissingProcessSettingTest,
    ::testing::Values(
        MissingProcessSettingParam{::flatbuffers::nullopt, true, true, true, "ShutdownTimeout"},
        MissingProcessSettingParam{2500U, false, true, true, "BinDir"},
        MissingProcessSettingParam{2500U, true, false, true, "WorkingDir"},
        MissingProcessSettingParam{2500U, true, true, false, "Sandbox"}),
    [](const ::testing::TestParamInfo<MissingProcessSettingParam>& param_info) {
        return param_info.param.name;
    });

TEST_F(ConverterTest, ConvertComponentValid)
{
    RecordProperty("Description", "convertComponent maps name and nested structs.");
    ::flatbuffers::FlatBufferBuilder fbb;
    ComponentParams params{};
    params.ready_timeout_ms = 1000U;
    const auto* ptr = buildComponent(fbb, params);

    auto result = convertComponent(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->name, Eq("TestComp"));
    EXPECT_THAT(result->deployment_config.ready_timeout_ms, Eq(1000U));
    EXPECT_THAT(result->component_properties.ready_condition, ::testing::VariantWith<ProcessStarted>(::testing::_));
    ASSERT_THAT(std::holds_alternative<ProcessConfig>(result->process), IsTrue());
    const ProcessConfig& process = std::get<ProcessConfig>(result->process);
    EXPECT_THAT(process.process_command.executablePath(), Eq("/opt/bin/my_binary"));
    char* const* argv = process.process_command.argv();
    EXPECT_STREQ(argv[0], "/opt/bin/my_binary");
    EXPECT_STREQ(argv[1], "--flag");
    EXPECT_EQ(argv[2], nullptr);
}

TEST_F(ConverterTest, ConvertComponentWithInvalidProcessReturnsError)
{
    RecordProperty("Description", "convertComponent propagates invalid process settings.");
    ::flatbuffers::FlatBufferBuilder fbb;
    ComponentParams params{};
    params.with_sandbox = false;
    const auto* ptr = buildComponent(fbb, params);

    auto result = convertComponent(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

/// @brief Settings of a component without binary_name and without the settings which require a process.
ComponentParams componentWithoutProcess(const ReadyConditionKind ready_condition)
{
    ComponentParams params{};
    params.binary_name = std::nullopt;
    params.ready_condition = ready_condition;
    params.with_process_arguments = false;
    params.shutdown_timeout_ms = ::flatbuffers::nullopt;
    params.with_bin_dir = false;
    params.with_working_dir = false;
    params.with_sandbox = false;
    return params;
}

struct ComponentWithoutProcessParam
{
    ReadyConditionKind ready_condition;
    const char* name;
};

class ComponentWithoutProcessTest : public ConverterTest,
                                    public ::testing::WithParamInterface<ComponentWithoutProcessParam>
{
};

TEST_P(ComponentWithoutProcessTest, HasNoProcess)
{
    RecordProperty(
        "Description",
        "A component without binary_name has no process. It may have a ready condition which needs no process, and "
        "needs no process specific deployment settings.");
    ::flatbuffers::FlatBufferBuilder fbb;
    const auto* ptr = buildComponent(fbb, componentWithoutProcess(GetParam().ready_condition));

    auto result = convertComponent(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(std::holds_alternative<std::monostate>(result->process), IsTrue());
    EXPECT_THAT(result->component_properties.depends_on, Eq(std::vector<std::string>{"other"}));
}

INSTANTIATE_TEST_SUITE_P(
    ReadyConditions,
    ComponentWithoutProcessTest,
    ::testing::Values(
        ComponentWithoutProcessParam{ReadyConditionKind::kNone, "None"},
        ComponentWithoutProcessParam{ReadyConditionKind::kFileState, "FileState"},
        ComponentWithoutProcessParam{ReadyConditionKind::kDelay, "Delay"}),
    [](const ::testing::TestParamInfo<ComponentWithoutProcessParam>& param_info) {
        return param_info.param.name;
    });

TEST_F(ConverterTest, ConvertComponentWithoutProcessIgnoresProcessSettings)
{
    RecordProperty(
        "Description", "The process specific deployment settings of a component without binary_name are ignored.");
    ::flatbuffers::FlatBufferBuilder fbb;
    ComponentParams params{};
    params.binary_name = std::nullopt;
    params.ready_condition = ReadyConditionKind::kNone;
    params.with_process_arguments = false;
    const auto* ptr = buildComponent(fbb, params);

    auto result = convertComponent(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(std::holds_alternative<std::monostate>(result->process), IsTrue());
}

struct InvalidWithoutProcessParam
{
    ReadyConditionKind ready_condition;
    bool with_process_arguments;
    bool with_alive_supervision;
    ::flatbuffers::Optional<fb::Role> role;
    const char* name;
};

class InvalidWithoutProcessTest : public ConverterTest, public ::testing::WithParamInterface<InvalidWithoutProcessParam>
{
};

TEST_P(InvalidWithoutProcessTest, ReturnsError)
{
    RecordProperty(
        "Description",
        "A component without binary_name must not set a ready condition which needs a process, process_arguments, "
        "alive_supervision or a role.");
    ::flatbuffers::FlatBufferBuilder fbb;
    ComponentParams params = componentWithoutProcess(GetParam().ready_condition);
    params.with_process_arguments = GetParam().with_process_arguments;
    params.with_alive_supervision = GetParam().with_alive_supervision;
    params.role = GetParam().role;
    const auto* ptr = buildComponent(fbb, params);

    auto result = convertComponent(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

INSTANTIATE_TEST_SUITE_P(
    ProcessOnlySettings,
    InvalidWithoutProcessTest,
    ::testing::Values(
        InvalidWithoutProcessParam{
            ReadyConditionKind::kProcessStarted,
            false,
            false,
            ::flatbuffers::nullopt,
            "ProcessStarted"},
        InvalidWithoutProcessParam{
            ReadyConditionKind::kRunningReported,
            false,
            false,
            ::flatbuffers::nullopt,
            "RunningReported"},
        InvalidWithoutProcessParam{
            ReadyConditionKind::kProcessExited,
            false,
            false,
            ::flatbuffers::nullopt,
            "ProcessExited"},
        InvalidWithoutProcessParam{ReadyConditionKind::kNone, true, false, ::flatbuffers::nullopt, "ProcessArguments"},
        InvalidWithoutProcessParam{ReadyConditionKind::kNone, false, true, ::flatbuffers::nullopt, "AliveSupervision"},
        InvalidWithoutProcessParam{ReadyConditionKind::kNone, false, false, fb::Role::StateManager, "Role"}),
    [](const ::testing::TestParamInfo<InvalidWithoutProcessParam>& param_info) {
        return param_info.param.name;
    });

class CleanExitAllowedWithoutProcessTest : public ConverterTest,
                                           public ::testing::WithParamInterface<ReadyConditionKind>
{
};

TEST_P(CleanExitAllowedWithoutProcessTest, ReturnsError)
{
    RecordProperty(
        "Description",
        "A component without binary_name must not set clean_exit_allowed, as it has no process to exit.");
    RecordProperty("PartiallyVerifies", "comp_req__launch_man__rc_clean_exit");
    ::flatbuffers::FlatBufferBuilder fbb;
    ComponentParams params = componentWithoutProcess(GetParam());
    params.clean_exit_allowed = true;
    const auto* ptr = buildComponent(fbb, params);

    auto result = convertComponent(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

INSTANTIATE_TEST_SUITE_P(
    ReadyConditionsWithoutProcess,
    CleanExitAllowedWithoutProcessTest,
    ::testing::Values(ReadyConditionKind::kFileState, ReadyConditionKind::kDelay),
    [](const ::testing::TestParamInfo<ReadyConditionKind>& param_info) {
        return (param_info.param == ReadyConditionKind::kFileState) ? "FileState" : "Delay";
    });

TEST_F(ConverterTest, ConvertComponentWithDelayLessThanReadyTimeout)
{
    RecordProperty("Description", "convertComponent accepts a delay_ms which is less than ready_timeout_ms.");
    ::flatbuffers::FlatBufferBuilder fbb;
    ComponentParams params{};
    params.ready_condition = ReadyConditionKind::kDelay;
    params.delay_ms = 999U;
    params.ready_timeout_ms = 1000U;
    const auto* ptr = buildComponent(fbb, params);

    auto result = convertComponent(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(
        result->component_properties.ready_condition,
        ::testing::VariantWith<Delay>(::testing::Field(&Delay::delay, Eq(std::chrono::milliseconds{999}))));
}

TEST_F(ConverterTest, ConvertComponentWithDelayNotLessThanReadyTimeoutReturnsError)
{
    RecordProperty(
        "Description", "convertComponent returns InvalidFormat if delay_ms is not less than ready_timeout_ms.");
    ::flatbuffers::FlatBufferBuilder fbb;
    ComponentParams params{};
    params.ready_condition = ReadyConditionKind::kDelay;
    params.delay_ms = 1000U;
    params.ready_timeout_ms = 1000U;
    const auto* ptr = buildComponent(fbb, params);

    auto result = convertComponent(ptr, priority_ranges_);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertComponentsValid)
{
    RecordProperty("Description", "convertComponents maps multiple components in order.");
    ::flatbuffers::FlatBufferBuilder fbb;

    auto build_comp = [&](const char* name) {
        ComponentParams params{};
        params.name = name;
        return buildComponentOffset(fbb, params);
    };

    auto comp_a = build_comp("CompA");
    auto comp_b = build_comp("CompB");
    auto comp_c = build_comp("CompC");
    auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{comp_a, comp_b, comp_c});
    fbb.Finish(comps);
    const auto* ptr =
        ::flatbuffers::GetRoot<::flatbuffers::Vector<::flatbuffers::Offset<fb::Component>>>(fbb.GetBufferPointer());

    auto result = convertComponents(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    ASSERT_THAT(result->size(), Eq(3U));
    EXPECT_THAT((*result)[0].name, Eq("CompA"));
    EXPECT_THAT((*result)[1].name, Eq("CompB"));
    EXPECT_THAT((*result)[2].name, Eq("CompC"));
}

TEST_F(ConverterTest, ConvertComponentsWithInvalidComponentReturnsError)
{
    RecordProperty("Description", "convertComponents returns error when a component has invalid fields.");
    ::flatbuffers::FlatBufferBuilder fbb;

    ComponentParams params{};
    params.name = "BadComp";
    params.ready_condition = ReadyConditionKind::kDelay;
    params.delay_ms = 0U;
    auto comp = buildComponentOffset(fbb, params);
    auto comps = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::Component>>{comp});
    fbb.Finish(comps);
    const auto* ptr =
        ::flatbuffers::GetRoot<::flatbuffers::Vector<::flatbuffers::Offset<fb::Component>>>(fbb.GetBufferPointer());

    auto result = convertComponents(ptr);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertRunTargetsValid)
{
    RecordProperty("Description", "convertRunTargets maps multiple Run Targets in order.");
    ::flatbuffers::FlatBufferBuilder fbb;

    auto build_rt = [&](const char* name, const char* recovery_target) {
        auto switch_target = fbb.CreateString(recovery_target);
        auto switch_action = fb::CreateSwitchRunTargetAction(fbb, switch_target);
        auto rt_name = fbb.CreateString(name);
        return fb::CreateRunTarget(fbb, rt_name, 0 /*depends_on*/, 1000 /*transition_timeout_ms*/, switch_action);
    };

    auto rt_a = build_rt("Startup", "SafeState");
    auto rt_b = build_rt("Running", "fallback_run_target");
    auto rts = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::RunTarget>>{rt_a, rt_b});
    fbb.Finish(rts);
    const auto* ptr =
        ::flatbuffers::GetRoot<::flatbuffers::Vector<::flatbuffers::Offset<fb::RunTarget>>>(fbb.GetBufferPointer());

    auto result = convertRunTargets(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    ASSERT_THAT(result->size(), Eq(2U));
    EXPECT_THAT((*result)[0].name, Eq("Startup"));
    EXPECT_THAT((*result)[0].recovery_action.run_target, Eq("SafeState"));
    EXPECT_THAT((*result)[1].name, Eq("Running"));
    EXPECT_THAT((*result)[1].recovery_action.run_target, Eq("fallback_run_target"));
}

TEST_F(ConverterTest, ConvertRunTargetsWithInvalidRunTargetReturnsError)
{
    RecordProperty("Description", "convertRunTargets returns error when a Run Target has invalid fields.");
    ::flatbuffers::FlatBufferBuilder fbb;

    auto switch_target = fbb.CreateString("SafeState");
    auto switch_action = fb::CreateSwitchRunTargetAction(fbb, switch_target);
    auto rt_name = fbb.CreateString("BadRT");
    auto rt = fb::CreateRunTarget(
        fbb,
        rt_name,

        0 /*depends_on*/,
        ::flatbuffers::nullopt /*transition_timeout_ms*/,
        switch_action);
    auto rts = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::RunTarget>>{rt});
    fbb.Finish(rts);
    const auto* ptr =
        ::flatbuffers::GetRoot<::flatbuffers::Vector<::flatbuffers::Offset<fb::RunTarget>>>(fbb.GetBufferPointer());

    auto result = convertRunTargets(ptr);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertRunTargetValid)
{
    RecordProperty("Description", "convertRunTarget maps all fields correctly.");
    ::flatbuffers::FlatBufferBuilder fbb;

    auto switch_target = fbb.CreateString("SafeState");
    auto switch_action = fb::CreateSwitchRunTargetAction(fbb, switch_target);
    auto rt_name = fbb.CreateString("Startup");
    auto rt_dep = fbb.CreateString("component_a");
    auto rt_deps = fbb.CreateVector(std::vector<::flatbuffers::Offset<::flatbuffers::String>>{rt_dep});
    auto rt = fb::CreateRunTarget(fbb, rt_name, rt_deps, 5000 /*transition_timeout_ms*/, switch_action);
    fbb.Finish(rt);
    const auto* ptr = ::flatbuffers::GetRoot<fb::RunTarget>(fbb.GetBufferPointer());

    auto result = convertRunTarget(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->name, Eq("Startup"));
    ASSERT_THAT(result->depends_on.size(), Eq(1U));
    EXPECT_THAT(result->depends_on[0], Eq("component_a"));
    EXPECT_THAT(result->transition_timeout_ms, Eq(5000U));
    EXPECT_THAT(result->recovery_action.run_target, Eq("SafeState"));
}

TEST_F(ConverterTest, ConvertRunTargetMissingTransitionTimeoutReturnsError)
{
    RecordProperty("Description", "Missing transition_timeout_ms returns InvalidFormat.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto switch_target = fbb.CreateString("SafeState");
    auto switch_action = fb::CreateSwitchRunTargetAction(fbb, switch_target);
    auto rt_name = fbb.CreateString("Startup");
    auto rt = fb::CreateRunTarget(
        fbb,
        rt_name,

        0 /*depends_on*/,
        ::flatbuffers::nullopt /*transition_timeout_ms*/,
        switch_action);
    fbb.Finish(rt);
    const auto* ptr = ::flatbuffers::GetRoot<fb::RunTarget>(fbb.GetBufferPointer());

    auto result = convertRunTarget(ptr);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertFallbackRunTargetValid)
{
    RecordProperty("Description", "convertFallbackRunTarget maps all fields correctly.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto dep = fbb.CreateString("critical_comp");
    auto deps = fbb.CreateVector(std::vector<::flatbuffers::Offset<::flatbuffers::String>>{dep});
    auto frt = fb::CreateFallbackRunTarget(fbb, deps, 10000 /*transition_timeout_ms*/);
    fbb.Finish(frt);
    const auto* ptr = ::flatbuffers::GetRoot<fb::FallbackRunTarget>(fbb.GetBufferPointer());

    auto result = convertFallbackRunTarget(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    ASSERT_THAT(result->depends_on.size(), Eq(1U));
    EXPECT_THAT(result->depends_on[0], Eq("critical_comp"));
    EXPECT_THAT(result->transition_timeout_ms, Eq(10000U));
}

TEST_F(ConverterTest, ConvertFallbackRunTargetMissingTimeoutReturnsError)
{
    RecordProperty("Description", "Missing transition_timeout_ms returns InvalidFormat.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto frt = fb::CreateFallbackRunTarget(fbb);
    fbb.Finish(frt);
    const auto* ptr = ::flatbuffers::GetRoot<fb::FallbackRunTarget>(fbb.GetBufferPointer());

    auto result = convertFallbackRunTarget(ptr);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertAliveSupervisionNullReturnsDefault)
{
    RecordProperty("Description", "convertAliveSupervision with nullptr returns default.");
    auto result = convertAliveSupervision(nullptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->evaluation_cycle_ms, Eq(0U));
}

TEST_F(ConverterTest, ConvertAliveSupervisionValid)
{
    RecordProperty("Description", "convertAliveSupervision maps evaluation_cycle_ms, and enabled defaults to true.");
    RecordProperty("PartiallyVerifies", "comp_req__launch_man__alive_global_switch");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto as = fb::CreateAliveSupervision(fbb, 250 /*evaluation_cycle_ms*/);
    fbb.Finish(as);
    const auto* ptr = ::flatbuffers::GetRoot<fb::AliveSupervision>(fbb.GetBufferPointer());

    auto result = convertAliveSupervision(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->evaluation_cycle_ms, Eq(250U));
    EXPECT_THAT(result->enabled, IsTrue());
}

TEST_F(ConverterTest, ConvertAliveSupervisionDisabled)
{
    RecordProperty("Description", "convertAliveSupervision maps the global switch enabled.");
    RecordProperty("PartiallyVerifies", "comp_req__launch_man__alive_global_switch");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto as = fb::CreateAliveSupervision(fbb, 250 /*evaluation_cycle_ms*/, false /*enabled*/);
    fbb.Finish(as);
    const auto* ptr = ::flatbuffers::GetRoot<fb::AliveSupervision>(fbb.GetBufferPointer());

    auto result = convertAliveSupervision(ptr);
    ASSERT_THAT(result.has_value(), IsTrue());
    EXPECT_THAT(result->enabled, IsFalse());
}

TEST_F(ConverterTest, ConvertAliveSupervisionMissingCycleReturnsError)
{
    RecordProperty("Description", "Missing evaluation_cycle_ms returns InvalidFormat.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto as = fb::CreateAliveSupervision(fbb, ::flatbuffers::nullopt /*evaluation_cycle_ms*/);
    fbb.Finish(as);
    const auto* ptr = ::flatbuffers::GetRoot<fb::AliveSupervision>(fbb.GetBufferPointer());

    auto result = convertAliveSupervision(ptr);
    ASSERT_THAT(result.has_value(), IsFalse());
    EXPECT_THAT(result.error(), Eq(IConfigLoader::Error::InvalidFormat));
}

TEST_F(ConverterTest, ConvertEnvironmentalVariables)
{
    RecordProperty("Description", "convertEnvironmentalVariables maps key-value pairs correctly.");
    ::flatbuffers::FlatBufferBuilder fbb;
    auto k1 = fbb.CreateString("PATH");
    auto v1 = fbb.CreateString("/usr/bin");
    auto ev1 = fb::CreateEnvironmentalVariable(fbb, k1, v1);
    auto k2 = fbb.CreateString("HOME");
    auto v2 = fbb.CreateString("/root");
    auto ev2 = fb::CreateEnvironmentalVariable(fbb, k2, v2);
    auto env_vars = fbb.CreateVector(std::vector<::flatbuffers::Offset<fb::EnvironmentalVariable>>{ev1, ev2});
    fbb.Finish(env_vars);
    const auto* ptr = ::flatbuffers::GetRoot<::flatbuffers::Vector<::flatbuffers::Offset<fb::EnvironmentalVariable>>>(
        fbb.GetBufferPointer());

    auto result = convertEnvironmentalVariables(ptr);
    ASSERT_THAT(result.size(), Eq(2U));
    auto it = result.begin();
    EXPECT_THAT(it->key(), Eq("PATH"));
    EXPECT_THAT(it->value(), Eq("/usr/bin"));
    ++it;
    EXPECT_THAT(it->key(), Eq("HOME"));
    EXPECT_THAT(it->value(), Eq("/root"));
}

TEST_F(ConverterTest, ConvertEnvironmentalVariablesNullReturnsEmpty)
{
    RecordProperty("Description", "convertEnvironmentalVariables with nullptr returns empty Environment.");
    auto result = convertEnvironmentalVariables(nullptr);
    EXPECT_THAT(result.size(), Eq(0U));
}

}  // namespace
}  // namespace score::mw::lifecycle::internal::configuration
