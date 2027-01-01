// *******************************************************************************
// Copyright (c) 2026 Contributors to the Eclipse Foundation
//
// See the NOTICE file(s) distributed with this work for additional
// information regarding copyright ownership.
//
// This program and the accompanying materials are made available under the
// terms of the Apache License Version 2.0 which is available at
// https://www.apache.org/licenses/LICENSE-2.0
//
// SPDX-License-Identifier: Apache-2.0
// *******************************************************************************
#include "score/health_monitor/src/cpp/configuration/json_configuration_loader.h"

#include "score/filesystem/filesystem_mock.h"
#include "score/health_monitor/error.h"
#include "score/health_monitor/health_monitor.h"
#include "score/health_monitor/src/cpp/configuration/configuration_loader.h"
#include "score/health_monitor/src/cpp/internal/health_monitor_impl.h"
#include "score/health_monitor/src/cpp/internal/test_helpers.h"
#include "score/health_monitor/supervisor_client.h"
#include "score/health_monitor/tag.h"
#include "score/health_monitor/thread_parameters.h"
#include "score/health_monitor/time_range.h"
#include "score/json/json_parser.h"
#include "score/os/time.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <score/utility.hpp>

#include <sys/stat.h>
#include <unistd.h>
#include <chrono>
#include <cstddef>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

using namespace score::health_monitor;
using namespace score::health_monitor::details;

namespace
{

/// @brief Records the test properties of a test that checks the file format, which no requirement covers.
void RecordFormatTest(const std::string& technique, const std::string& description)
{
    ::testing::Test::RecordProperty("TestType", "interface-test");
    ::testing::Test::RecordProperty("DerivationTechnique", technique);
    ::testing::Test::RecordProperty("Description", description);
}

/// @brief Records the test properties of a test that checks a rule of `requirement` through a configuration file.
void RecordRuleTest(const std::string& requirement, const std::string& technique, const std::string& description)
{
    ::testing::Test::RecordProperty("PartiallyVerifies", requirement);
    ::testing::Test::RecordProperty("TestType", "requirements-based");
    ::testing::Test::RecordProperty("DerivationTechnique", technique);
    ::testing::Test::RecordProperty("Description", description);
}

/// @brief Returns a configuration with `root_members` (each followed by a comma) and one heartbeat monitor "hb".
/// @param heartbeat_members Members of the heartbeat monitor besides its tag, without a trailing comma.
std::string Configuration(
    const std::string_view root_members = "",
    const std::string_view heartbeat_members = R"("range":{"min_ms":100,"max_ms":200})")
{
    return std::string{R"({"schema_version":1,)"} + std::string{root_members} +
           R"("heartbeat_monitors":[{"tag":"hb",)" + std::string{heartbeat_members} + "}]}";
}

/// @brief Returns a configuration with one heartbeat monitor "hb" whose range is `range`.
std::string WithRange(const std::string_view range)
{
    return Configuration("", std::string{R"("range":)"} + std::string{range});
}

/// @brief Returns a configuration with `members` after `schema_version`.
std::string Root(const std::string_view members)
{
    return std::string{R"({"schema_version":1,)"} + std::string{members} + "}";
}

/// @brief Returns a configuration with one deadline monitor "dm" with `members` besides its tag.
std::string DeadlineMonitor(const std::string_view members)
{
    return Root(std::string{R"("deadline_monitors":[{"tag":"dm",)"} + std::string{members} + "}]");
}

/// @brief Returns a configuration with one logic monitor "lm" with `members` besides its tag.
std::string LogicMonitor(const std::string_view members)
{
    return Root(std::string{R"("logic_monitors":[{"tag":"lm",)"} + std::string{members} + "}]");
}

/// @brief Returns the minimal heartbeat configuration with the given thread parameters.
std::string WithThreadParameters(const std::string_view thread_parameters)
{
    return Configuration(std::string{R"("thread_parameters":)"} + std::string{thread_parameters} + ",");
}

/// @brief Writes `content` to the file `name` in the test temporary directory and returns its path.
std::string WriteTemporaryFile(const std::string& name, const std::string& content)
{
    const std::string path{::testing::TempDir() + name};
    std::ofstream file{path, std::ios::trunc};
    file << content;
    return path;
}

/// @brief Writes `json` to a temporary file and loads it.
score::Result<HealthMonitorConfig> LoadText(const std::string_view json)
{
    return JsonConfigurationLoader{}.Load(WriteTemporaryFile("configuration.json", std::string{json}));
}

/// @brief Creates the health monitor from `config`.
score::Result<std::unique_ptr<HealthMonitorImpl>> Create(HealthMonitorConfig&& config)
{
    return HealthMonitorImpl::Create(std::move(config), SupervisorClient::Create(), score::os::Time::instance());
}

/// @brief Reads `json` and creates the health monitor from it.
score::Result<std::unique_ptr<HealthMonitorImpl>> ParseAndCreate(const std::string_view json)
{
    score::Result<HealthMonitorConfig> config{LoadText(json)};
    if (!config.has_value())
    {
        return score::MakeUnexpected<std::unique_ptr<HealthMonitorImpl>>(config.error());
    }

    return Create(*std::move(config));
}

/// @brief Fails the calling test unless reading every configuration in `configurations` gives `code`.
void ExpectEachError(const std::initializer_list<std::string> configurations, const ErrorCode code)
{
    for (const std::string& configuration : configurations)
    {
        SCOPED_TRACE(configuration);
        ExpectError(LoadText(configuration), code);
    }
}

/// @brief Fails the calling test unless each configuration parses and creating the health monitor from it gives `code`.
void ExpectEachCreateError(const std::initializer_list<std::string> configurations, const ErrorCode code)
{
    for (const std::string& configuration : configurations)
    {
        SCOPED_TRACE(configuration);
        score::Result<HealthMonitorConfig> config{LoadText(configuration)};
        ASSERT_TRUE(config.has_value());
        ExpectError(Create(*std::move(config)), code);
    }
}

TEST(JsonConfigurationLoaderTest, ParsesMinimalHeartbeatConfiguration)
{
    RecordFormatTest("equivalence-classes", "Check that a configuration with one heartbeat monitor creates it.");

    auto health_monitor = ParseAndCreate(Configuration());

    ASSERT_TRUE(health_monitor.has_value());
    EXPECT_TRUE(health_monitor.value()->GetHeartbeatMonitor(MonitorTagView{"hb"}).has_value());
}

TEST(JsonConfigurationLoaderTest, ParseFillsTheConfig)
{
    RecordFormatTest(
        "equivalence-classes", "Check that every key of the configuration is read into the configuration struct.");

    const score::Result<HealthMonitorConfig> config{LoadText(
        R"({"schema_version":1,"supervisor_api_cycle_ms":40,"internal_processing_cycle_ms":20,)"
        R"("thread_parameters":{"scheduler_parameters":{"policy":"RR","priority":5},"affinity":[0,1],)"
        R"("stack_size":262144},)"
        R"("deadline_monitors":[{"tag":"dm","deadlines":[{"tag":"d","range":{"min_ms":1,"max_ms":5}}]}],)"
        R"("heartbeat_monitors":[{"tag":"hb","range":{"min_ms":100,"max_ms":200}}],)"
        R"("logic_monitors":[{"tag":"lm","initial_state":"Init","states":[)"
        R"({"tag":"Init","allowed_states":["Run"]},{"tag":"Run","allowed_states":[]}]}]})")};

    ASSERT_TRUE(config.has_value());
    EXPECT_EQ(config.value().supervisor_api_cycle, std::chrono::milliseconds{40});
    EXPECT_EQ(config.value().internal_processing_cycle, std::chrono::milliseconds{20});

    const ThreadParameters& thread_parameters{config.value().thread_parameters};
    ASSERT_TRUE(thread_parameters.GetSchedulerParameters().has_value());
    EXPECT_EQ(thread_parameters.GetSchedulerParameters()->Policy(), SchedulerPolicy::kRoundRobin);
    EXPECT_EQ(thread_parameters.GetSchedulerParameters()->Priority(), 5);
    ASSERT_EQ(thread_parameters.GetAffinity().size(), 2U);
    EXPECT_EQ(thread_parameters.GetAffinity()[0], 0U);
    EXPECT_EQ(thread_parameters.GetAffinity()[1], 1U);
    EXPECT_EQ(thread_parameters.GetStackSize(), std::optional<std::size_t>{262144U});

    ASSERT_EQ(config.value().deadline_monitors.size(), 1U);
    const DeadlineMonitorConfig& deadline_monitor{config.value().deadline_monitors[0]};
    EXPECT_EQ(deadline_monitor.tag, MonitorTagView{"dm"});
    ASSERT_EQ(deadline_monitor.deadlines.size(), 1U);
    EXPECT_EQ(deadline_monitor.deadlines[0].tag, DeadlineTagView{"d"});
    EXPECT_EQ(deadline_monitor.deadlines[0].range.Min(), std::chrono::milliseconds{1});
    EXPECT_EQ(deadline_monitor.deadlines[0].range.Max(), std::chrono::milliseconds{5});

    ASSERT_EQ(config.value().heartbeat_monitors.size(), 1U);
    const HeartbeatMonitorConfig& heartbeat_monitor{config.value().heartbeat_monitors[0]};
    EXPECT_EQ(heartbeat_monitor.tag, MonitorTagView{"hb"});
    EXPECT_EQ(heartbeat_monitor.range.Min(), std::chrono::milliseconds{100});
    EXPECT_EQ(heartbeat_monitor.range.Max(), std::chrono::milliseconds{200});

    ASSERT_EQ(config.value().logic_monitors.size(), 1U);
    const LogicMonitorConfig& logic_monitor{config.value().logic_monitors[0]};
    EXPECT_EQ(logic_monitor.tag, MonitorTagView{"lm"});
    EXPECT_EQ(logic_monitor.initial_state, StateTagView{"Init"});
    ASSERT_EQ(logic_monitor.states.size(), 2U);
    EXPECT_EQ(logic_monitor.states[0].state, StateTagView{"Init"});
    ASSERT_EQ(logic_monitor.states[0].allowed_states.size(), 1U);
    EXPECT_EQ(logic_monitor.states[0].allowed_states[0], StateTagView{"Run"});
    EXPECT_EQ(logic_monitor.states[1].state, StateTagView{"Run"});
    EXPECT_TRUE(logic_monitor.states[1].allowed_states.empty());
}

TEST(JsonConfigurationLoaderTest, ParseUsesSchemaDefaults)
{
    RecordFormatTest(
        "boundary-values",
        "Check that a configuration with only schema_version reads as the schema defaults, without a rule check.");

    const score::Result<HealthMonitorConfig> config{LoadText(R"({"schema_version":1})")};

    ASSERT_TRUE(config.has_value());
    const HealthMonitorConfig defaults{};
    EXPECT_EQ(config.value().supervisor_api_cycle, defaults.supervisor_api_cycle);
    EXPECT_EQ(config.value().internal_processing_cycle, defaults.internal_processing_cycle);
    EXPECT_TRUE(config.value().deadline_monitors.empty());
    EXPECT_TRUE(config.value().heartbeat_monitors.empty());
    EXPECT_TRUE(config.value().logic_monitors.empty());
    EXPECT_FALSE(config.value().thread_parameters.GetSchedulerParameters().has_value());
    EXPECT_TRUE(config.value().thread_parameters.GetAffinity().empty());
    EXPECT_FALSE(config.value().thread_parameters.GetStackSize().has_value());
}

TEST(JsonConfigurationLoaderTest, AcceptsNonAsciiTag)
{
    RecordFormatTest("equivalence-classes", "Check that a tag with non-ASCII UTF-8 text can be taken by that text.");

    auto health_monitor = ParseAndCreate(
        R"({"schema_version":1,"heartbeat_monitors":[{"tag":"Überwachung","range":{"min_ms":100,"max_ms":200}}]})");

    ASSERT_TRUE(health_monitor.has_value());
    EXPECT_TRUE(health_monitor.value()->GetHeartbeatMonitor(MonitorTagView{"Überwachung"}).has_value());
}

TEST(JsonConfigurationLoaderTest, RejectsInvalidJson)
{
    RecordFormatTest(
        "equivalence-classes",
        "Check that text that is not one JSON object without repeated keys is an invalid configuration.");

    ExpectEachError({"{", "", "[]", R"({"schema_version":1,"schema_version":1})"}, ErrorCode::kInvalidConfiguration);
}

TEST(JsonConfigurationLoaderTest, RejectsByteOrderMark)
{
    RecordFormatTest(
        "error-guessing", "Check that a UTF-8 byte order mark before the JSON is an invalid configuration.");

    ExpectError(LoadText("\xEF\xBB\xBF" + Configuration()), ErrorCode::kInvalidConfiguration);
}

TEST(JsonConfigurationLoaderTest, RejectsMissingOrNonIntegerSchemaVersion)
{
    RecordFormatTest(
        "equivalence-classes", "Check that a missing or non-integer schema_version is an invalid configuration.");

    ExpectEachError(
        {R"({"heartbeat_monitors":[{"tag":"hb","range":{"min_ms":100,"max_ms":200}}]})",
         R"({"schema_version":"1","heartbeat_monitors":[{"tag":"hb","range":{"min_ms":100,"max_ms":200}}]})"},
        ErrorCode::kInvalidConfiguration);
}

TEST(JsonConfigurationLoaderTest, RejectsUnsupportedSchemaVersion)
{
    RecordFormatTest("boundary-values", "Check that a schema_version other than 1 is an unsupported version.");

    ExpectEachError(
        {R"({"schema_version":0,"heartbeat_monitors":[{"tag":"hb","range":{"min_ms":100,"max_ms":200}}]})",
         R"({"schema_version":2,"heartbeat_monitors":[{"tag":"hb","range":{"min_ms":100,"max_ms":200}}]})"},
        ErrorCode::kUnsupportedConfigurationVersion);
}

TEST(JsonConfigurationLoaderTest, VersionErrorWinsOverUnknownKey)
{
    RecordFormatTest(
        "error-guessing",
        "Check that an unsupported schema_version is reported before an unknown key of that version.");

    ExpectError(LoadText(R"({"schema_version":2,"unknown":1})"), ErrorCode::kUnsupportedConfigurationVersion);
}

TEST(JsonConfigurationLoaderTest, RejectsUnknownKeys)
{
    RecordFormatTest(
        "equivalence-classes",
        "Check that a key the schema does not define is an invalid configuration at every level.");

    ExpectEachError(
        {Configuration(R"("unknown":1,)"),
         Configuration("", R"("range":{"min_ms":100,"max_ms":200},"unknown":1)"),
         WithRange(R"({"min_ms":100,"max_ms":200,"unknown":1})")},
        ErrorCode::kInvalidConfiguration);
}

TEST(JsonConfigurationLoaderTest, RejectsMissingHeartbeatKeys)
{
    RecordFormatTest(
        "equivalence-classes", "Check that a missing required key of a heartbeat monitor is an invalid configuration.");

    ExpectEachError(
        {R"({"schema_version":1,"heartbeat_monitors":[{"range":{"min_ms":100,"max_ms":200}}]})",
         R"({"schema_version":1,"heartbeat_monitors":[{"tag":"hb"}]})",
         WithRange(R"({"max_ms":200})"),
         WithRange(R"({"min_ms":100})")},
        ErrorCode::kInvalidConfiguration);
}

TEST(JsonConfigurationLoaderTest, RejectsWrongTypes)
{
    RecordFormatTest(
        "equivalence-classes", "Check that a value of the wrong JSON type or width is an invalid configuration.");

    ExpectEachError(
        {R"({"schema_version":1,"heartbeat_monitors":[{"tag":5,"range":{"min_ms":100,"max_ms":200}}]})",
         Configuration("", R"("range":"x")"),
         R"({"schema_version":1,"heartbeat_monitors":{}})",
         WithRange(R"({"min_ms":true,"max_ms":200})"),
         WithRange(R"({"min_ms":-1,"max_ms":200})"),
         WithRange(R"({"min_ms":100,"max_ms":9223372036854775808})"),
         WithRange(R"({"min_ms":9223372036854775808,"max_ms":9223372036854775808})")},
        ErrorCode::kInvalidConfiguration);
}

TEST(JsonConfigurationLoaderTest, RejectsFractionalNumbers)
{
    RecordFormatTest("error-guessing", "Check that a number with a non-zero fraction is not accepted as an integer.");

    ExpectError(LoadText(WithRange(R"({"min_ms":1.5,"max_ms":200})")), ErrorCode::kInvalidConfiguration);
}

TEST(JsonConfigurationLoaderTest, AcceptsIntegralNumbersWithFractionOrExponent)
{
    RecordFormatTest(
        "equivalence-classes",
        "Check that an integral number written with a fraction or an exponent is an integer, as in the schema.");

    const score::Result<HealthMonitorConfig> config{LoadText(WithRange(R"({"min_ms":100.0,"max_ms":2e2})"))};

    ASSERT_TRUE(config.has_value());
    ASSERT_EQ(config.value().heartbeat_monitors.size(), 1U);
    EXPECT_EQ(config.value().heartbeat_monitors[0].range.Min(), std::chrono::milliseconds{100});
    EXPECT_EQ(config.value().heartbeat_monitors[0].range.Max(), std::chrono::milliseconds{200});
    EXPECT_TRUE(LoadText(R"({"schema_version":1.0})").has_value());
}

TEST(JsonConfigurationLoaderTest, RejectsNegativeNumberWithFraction)
{
    RecordFormatTest(
        "boundary-values", "Check that a negative number written with a fraction is out of range for a duration.");

    ExpectError(LoadText(WithRange(R"({"min_ms":-1.0,"max_ms":200})")), ErrorCode::kInvalidConfiguration);
}

TEST(JsonConfigurationLoaderTest, RejectsMinAboveMax)
{
    RecordRuleTest(
        "comp_req__health_monitor__cfg_time_range",
        "boundary-values",
        "Check that a range with min_ms above max_ms is an invalid configuration and does not abort.");

    ExpectError(LoadText(WithRange(R"({"min_ms":201,"max_ms":200})")), ErrorCode::kInvalidConfiguration);
}

TEST(JsonConfigurationLoaderTest, RejectsZeroCycles)
{
    RecordFormatTest(
        "boundary-values", "Check that a cycle of 0 ms is an invalid configuration, as the schema minimum is 1.");

    ExpectEachError(
        {Configuration(R"("internal_processing_cycle_ms":0,)"), Configuration(R"("supervisor_api_cycle_ms":0,)")},
        ErrorCode::kInvalidConfiguration);
}

TEST(JsonConfigurationLoaderTest, DefaultInternalCycleIs100Ms)
{
    RecordRuleTest(
        "comp_req__health_monitor__hb_cfg",
        "boundary-values",
        "Check that without internal_processing_cycle_ms the heartbeat range is checked against 100 ms.");

    ExpectError(ParseAndCreate(WithRange(R"({"min_ms":50,"max_ms":200})")), ErrorCode::kInvalidArgument);
    EXPECT_TRUE(ParseAndCreate(WithRange(R"({"min_ms":51,"max_ms":200})")).has_value());
}

TEST(JsonConfigurationLoaderTest, DefaultSupervisorCycleIs500Ms)
{
    RecordRuleTest(
        "comp_req__health_monitor__cfg_cycle_multiple",
        "boundary-values",
        "Check that without supervisor_api_cycle_ms the internal cycle must divide 500 ms.");

    ExpectError(
        ParseAndCreate(
            Configuration(R"("internal_processing_cycle_ms":300,)", R"("range":{"min_ms":200,"max_ms":400})")),
        ErrorCode::kInvalidArgument);
    EXPECT_TRUE(ParseAndCreate(
                    Configuration(R"("internal_processing_cycle_ms":250,)", R"("range":{"min_ms":200,"max_ms":400})"))
                    .has_value());
}

TEST(JsonConfigurationLoaderTest, UsesConfiguredCycles)
{
    RecordRuleTest(
        "comp_req__health_monitor__hb_cfg",
        "boundary-values",
        "Check that the configured cycles replace the defaults.");

    EXPECT_TRUE(ParseAndCreate(Configuration(
                                   R"("supervisor_api_cycle_ms":20,"internal_processing_cycle_ms":10,)",
                                   R"("range":{"min_ms":6,"max_ms":200})"))
                    .has_value());
}

TEST(JsonConfigurationLoaderTest, NoMonitorGivesNoMonitors)
{
    RecordRuleTest(
        "comp_req__health_monitor__cfg_no_monitor",
        "boundary-values",
        "Check that a configuration without a monitor gives no monitors.");

    ExpectEachCreateError(
        {R"({"schema_version":1})", R"({"schema_version":1,"heartbeat_monitors":[]})"}, ErrorCode::kNoMonitors);
}

TEST(JsonConfigurationLoaderTest, RepeatedTagGivesInvalidArgument)
{
    RecordRuleTest(
        "comp_req__health_monitor__monitor_id",
        "equivalence-classes",
        "Check that two monitors with the same tag give an invalid argument.");

    ExpectError(
        ParseAndCreate(
            R"({"schema_version":1,"heartbeat_monitors":[)"
            R"({"tag":"hb","range":{"min_ms":100,"max_ms":200}},)"
            R"({"tag":"hb","range":{"min_ms":100,"max_ms":200}}]})"),
        ErrorCode::kInvalidArgument);
}

TEST(JsonConfigurationLoaderTest, ParsesDeadlineMonitor)
{
    RecordFormatTest("equivalence-classes", "Check that a configured deadline monitor and its deadline can be taken.");

    auto health_monitor =
        ParseAndCreate(DeadlineMonitor(R"("deadlines":[{"tag":"d","range":{"min_ms":1,"max_ms":5}}])"));

    ASSERT_TRUE(health_monitor.has_value());
    auto deadline_monitor = health_monitor.value()->GetDeadlineMonitor(MonitorTagView{"dm"});
    ASSERT_TRUE(deadline_monitor.has_value());
    EXPECT_TRUE(deadline_monitor.value()->GetDeadline(DeadlineTagView{"d"}).has_value());
}

TEST(JsonConfigurationLoaderTest, ReadsTimeRangeAbove32Bits)
{
    RecordFormatTest(
        "boundary-values", "Check that the bounds of a time range are read up to the largest 63-bit value.");

    const auto config = LoadText(WithRange(R"({"min_ms":4294967296,"max_ms":9223372036854775807})"));

    ASSERT_TRUE(config.has_value());
    ASSERT_EQ(config.value().heartbeat_monitors.size(), 1U);
    const TimeRange& range{config.value().heartbeat_monitors.front().range};
    EXPECT_EQ(range.Min(), std::chrono::milliseconds{4294967296});
    EXPECT_EQ(range.Max(), std::chrono::milliseconds::max());
}

TEST(JsonConfigurationLoaderTest, DeadlineRangeHasTheLimitOfTheMonitor)
{
    RecordFormatTest(
        "boundary-values", "Check that a deadline range can have bounds above 32 bits, up to the 41-bit limit.");

    EXPECT_TRUE(ParseAndCreate(DeadlineMonitor(
                                   R"("deadlines":[{"tag":"d","range":{"min_ms":4294967296,"max_ms":2199023255551}}])"))
                    .has_value());
    ExpectError(
        ParseAndCreate(
            DeadlineMonitor(R"("deadlines":[{"tag":"d","range":{"min_ms":4294967296,"max_ms":2199023255552}}])")),
        ErrorCode::kInvalidArgument);
}

TEST(JsonConfigurationLoaderTest, RejectsMalformedDeadlineMonitor)
{
    RecordFormatTest(
        "equivalence-classes", "Check that a deadline monitor that breaks the schema is an invalid configuration.");

    ExpectEachError(
        {DeadlineMonitor(R"("unknown":1)"),
         DeadlineMonitor(R"("deadlines":[{"range":{"min_ms":1,"max_ms":5}}])"),
         DeadlineMonitor(R"("deadlines":[{"tag":"d"}])"),
         DeadlineMonitor(R"("deadlines":[{"tag":"d","range":{"min_ms":1,"max_ms":5},"unknown":1}])"),
         DeadlineMonitor(R"("deadlines":{})"),
         Root(R"("deadline_monitors":[{"deadlines":[]}])"),
         Root(R"("deadline_monitors":[{"tag":"dm"}])")},
        ErrorCode::kInvalidConfiguration);
}

TEST(JsonConfigurationLoaderTest, EmptyDeadlinesGiveInvalidArgument)
{
    RecordRuleTest(
        "comp_req__health_monitor__dl_cfg",
        "boundary-values",
        "Check that a deadline monitor without deadlines gives an invalid argument.");

    ExpectError(ParseAndCreate(DeadlineMonitor(R"("deadlines":[])")), ErrorCode::kInvalidArgument);
}

TEST(JsonConfigurationLoaderTest, ParsesLogicMonitor)
{
    RecordFormatTest("equivalence-classes", "Check that a configured logic monitor can be taken.");

    auto health_monitor = ParseAndCreate(LogicMonitor(
        R"("initial_state":"Init","states":[{"tag":"Init","allowed_states":["Run"]},{"tag":"Run","allowed_states":[]}])"));

    ASSERT_TRUE(health_monitor.has_value());
    EXPECT_TRUE(health_monitor.value()->GetLogicMonitor(MonitorTagView{"lm"}).has_value());
}

TEST(JsonConfigurationLoaderTest, RejectsMalformedLogicMonitor)
{
    RecordFormatTest(
        "equivalence-classes", "Check that a logic monitor that breaks the schema is an invalid configuration.");

    ExpectEachError(
        {Root(R"("logic_monitors":[{"initial_state":"Init","states":[{"tag":"Init","allowed_states":[]}]}])"),
         LogicMonitor(R"("states":[{"tag":"Init","allowed_states":[]}])"),
         LogicMonitor(R"("initial_state":"Init")"),
         LogicMonitor(R"("initial_state":"Init","states":[{"allowed_states":[]}])"),
         LogicMonitor(R"("initial_state":"Init","states":[{"tag":"Init"}])"),
         LogicMonitor(R"("initial_state":"Init","states":[{"tag":"Init","allowed_states":[1]}])"),
         LogicMonitor(R"("initial_state":"Init","states":[{"tag":"Init","allowed_states":[],"unknown":1}])"),
         LogicMonitor(R"("initial_state":"Init","states":[{"tag":"Init","allowed_states":[]}],"unknown":1)"),
         LogicMonitor(R"("initial_state":1,"states":[{"tag":"Init","allowed_states":[]}])")},
        ErrorCode::kInvalidConfiguration);
}

TEST(JsonConfigurationLoaderTest, LogicRuleViolationsGiveInvalidArgument)
{
    RecordRuleTest(
        "comp_req__health_monitor__lg_cfg_no_state, comp_req__health_monitor__lg_cfg_no_initial, "
        "comp_req__health_monitor__lg_cfg_undef_target",
        "equivalence-classes",
        "Check that a state graph without states, with an undefined initial state or target gives an invalid "
        "argument.");

    ExpectEachCreateError(
        {LogicMonitor(R"("initial_state":"Init","states":[])"),
         LogicMonitor(R"("initial_state":"Other","states":[{"tag":"Init","allowed_states":[]}])"),
         LogicMonitor(R"("initial_state":"Init","states":[{"tag":"Init","allowed_states":["Other"]}])")},
        ErrorCode::kInvalidArgument);
}

TEST(JsonConfigurationLoaderTest, AcceptsThreadParameters)
{
    RecordFormatTest("equivalence-classes", "Check that valid thread parameters are accepted.");

    // The lowest OTHER priority is 0 on Linux and 1 on QNX.
    const std::string priority{std::to_string(SchedulerPolicyPriorityMin(SchedulerPolicy::kOther))};
    const std::string thread_parameters{
        R"({"scheduler_parameters":{"policy":"OTHER","priority":)" + priority +
        R"(},"affinity":[0],"stack_size":262144})"};

    EXPECT_TRUE(ParseAndCreate(WithThreadParameters(thread_parameters)).has_value());
    EXPECT_TRUE(ParseAndCreate(WithThreadParameters("{}")).has_value());
}

TEST(JsonConfigurationLoaderTest, RejectsMalformedThreadParameters)
{
    RecordFormatTest(
        "equivalence-classes", "Check that thread parameters that break the schema are an invalid configuration.");

    ExpectEachError(
        {WithThreadParameters(R"({"scheduler_parameters":{"policy":"BATCH","priority":0}})"),
         WithThreadParameters(R"({"scheduler_parameters":{"priority":0}})"),
         WithThreadParameters(R"({"scheduler_parameters":{"policy":"OTHER"}})"),
         WithThreadParameters(R"({"scheduler_parameters":{"policy":"OTHER","priority":2147483648}})"),
         WithThreadParameters(R"({"scheduler_parameters":{"policy":"OTHER","priority":0,"unknown":1}})"),
         WithThreadParameters(R"({"affinity":[-1]})"),
         WithThreadParameters(R"({"affinity":[true]})"),
         WithThreadParameters(R"({"affinity":"0"})"),
         WithThreadParameters(R"({"stack_size":-1})"),
         WithThreadParameters(R"({"unknown":1})")},
        ErrorCode::kInvalidConfiguration);
}

TEST(JsonConfigurationLoaderTest, RejectsNullForOptionalObject)
{
    RecordFormatTest(
        "error-guessing", "Check that null for an optional object is an invalid configuration, not an unset value.");

    ExpectEachError(
        {WithThreadParameters("null"), WithThreadParameters(R"({"scheduler_parameters":null})")},
        ErrorCode::kInvalidConfiguration);
}

TEST(JsonConfigurationLoaderTest, ThreadRuleViolationsGiveInvalidArgument)
{
    RecordFormatTest(
        "boundary-values",
        "Check that a priority outside the policy range or an absent CPU gives an invalid argument.");

    ExpectEachCreateError(
        {WithThreadParameters(R"({"scheduler_parameters":{"policy":"FIFO","priority":0}})"),
         WithThreadParameters(R"({"affinity":[4096]})")},
        ErrorCode::kInvalidArgument);
}

TEST(JsonConfigurationLoaderTest, MissingFile)
{
    RecordFormatTest("equivalence-classes", "Check that a path without a file gives configuration file not found.");

    ExpectError(JsonConfigurationLoader{}.Load(::testing::TempDir() + "absent.json"), ErrorCode::kConfigFileNotFound);
}

TEST(JsonConfigurationLoaderTest, UnreadableFile)
{
    RecordFormatTest("equivalence-classes", "Check that a file without read permission gives permission denied.");
    if (::geteuid() == 0)
    {
        GTEST_SKIP() << "root reads every file.";
    }

    const std::string path{WriteTemporaryFile("unreadable.json", Configuration())};
    ASSERT_EQ(::chmod(path.c_str(), 0), 0);

    ExpectError(JsonConfigurationLoader{}.Load(path), ErrorCode::kConfigFilePermissionDenied);
}

TEST(JsonConfigurationLoaderTest, DirectoryIsInvalid)
{
    RecordFormatTest("error-guessing", "Check that a directory is an invalid configuration.");

    ExpectError(JsonConfigurationLoader{}.Load(::testing::TempDir()), ErrorCode::kInvalidConfiguration);
}

TEST(JsonConfigurationLoaderTest, FifoIsInvalid)
{
    RecordFormatTest("error-guessing", "Check that a FIFO is an invalid configuration and does not block the call.");

    const std::string path{::testing::TempDir() + "fifo.json"};
    score::cpp::ignore = ::unlink(path.c_str());
    ASSERT_EQ(::mkfifo(path.c_str(), S_IRUSR | S_IWUSR), 0);

    ExpectError(JsonConfigurationLoader{}.Load(path), ErrorCode::kInvalidConfiguration);
}

TEST(JsonConfigurationLoaderTest, CharacterDeviceIsInvalid)
{
    RecordFormatTest("error-guessing", "Check that a device without end of file is an invalid configuration.");

    ExpectError(JsonConfigurationLoader{}.Load("/dev/zero"), ErrorCode::kInvalidConfiguration);
}

TEST(JsonConfigurationLoaderTest, RejectsFileAboveSizeLimit)
{
    RecordFormatTest("boundary-values", "Check that a file above the size limit is an invalid configuration.");

    // The file is sparse, so it takes no disk space.
    const std::string path{WriteTemporaryFile("too_large.json", Configuration())};
    ASSERT_EQ(::truncate(path.c_str(), static_cast<off_t>(score::json::JsonParser::kMaxFileSize + 1U)), 0);

    ExpectError(JsonConfigurationLoader{}.Load(path), ErrorCode::kInvalidConfiguration);
}

TEST(JsonConfigurationLoaderTest, FileInPathIsNotFound)
{
    RecordFormatTest("equivalence-classes", "Check that a path through a file gives configuration file not found.");

    const std::string file{WriteTemporaryFile("not_a_directory", Configuration())};

    ExpectError(JsonConfigurationLoader{}.Load(file + "/hmon_config.json"), ErrorCode::kConfigFileNotFound);
}

TEST(JsonConfigurationLoaderTest, LoadsWrittenFile)
{
    RecordFormatTest("equivalence-classes", "Check that a configuration file is read into the configuration.");

    const score::Result<HealthMonitorConfig> config{
        JsonConfigurationLoader{}.Load(WriteTemporaryFile("minimal.json", Configuration()))};

    ASSERT_TRUE(config.has_value());
    ASSERT_EQ(config.value().heartbeat_monitors.size(), 1U);
    EXPECT_EQ(config.value().heartbeat_monitors[0].tag, MonitorTagView{"hb"});
}

TEST(JsonConfigurationLoaderTest, LoadsSchemaExample)
{
    RecordFormatTest(
        "equivalence-classes", "Check that the example configuration of the schema creates every monitor.");
    if (::sysconf(_SC_NPROCESSORS_ONLN) < 2)
    {
        GTEST_SKIP() << "The example sets the affinity to CPUs 0 and 1.";
    }

    score::Result<HealthMonitorConfig> config{
        JsonConfigurationLoader{}.Load("score/health_monitor/configuration/example/health_monitor_config.json")};
    ASSERT_TRUE(config.has_value());
    auto health_monitor = Create(*std::move(config));

    ASSERT_TRUE(health_monitor.has_value());
    EXPECT_TRUE(health_monitor.value()->GetDeadlineMonitor(MonitorTagView{"ControlLoopDeadlines"}).has_value());
    EXPECT_TRUE(health_monitor.value()->GetDeadlineMonitor(MonitorTagView{"CommunicationDeadlines"}).has_value());
    EXPECT_TRUE(health_monitor.value()->GetHeartbeatMonitor(MonitorTagView{"PlannerHeartbeat"}).has_value());
    EXPECT_TRUE(health_monitor.value()->GetHeartbeatMonitor(MonitorTagView{"WorkerHeartbeat"}).has_value());
    EXPECT_TRUE(health_monitor.value()->GetLogicMonitor(MonitorTagView{"OperationModeFlow"}).has_value());
}

/// @brief Directory of the configuration files that the schema rejects, relative to the main runfiles directory.
constexpr std::string_view kInvalidFilesDirectory{"scripts/config_mapping/tests/health_monitor/invalid/"};

class SchemaInvalidFileTest : public ::testing::TestWithParam<std::string_view>
{
};

TEST_P(SchemaInvalidFileTest, IsAnInvalidConfiguration)
{
    RecordFormatTest("equivalence-classes", "Check that a file that the schema rejects is an invalid configuration.");

    ExpectError(
        JsonConfigurationLoader{}.Load(std::string{kInvalidFilesDirectory} + std::string{GetParam()}),
        ErrorCode::kInvalidConfiguration);
}

INSTANTIATE_TEST_SUITE_P(
    JsonConfigurationLoaderTest,
    SchemaInvalidFileTest,
    ::testing::Values(
        "missing_max_ms.json",
        "missing_min_ms.json",
        "missing_monitor_tag.json",
        "missing_schema_version.json",
        "unknown_key.json"));

TEST(JsonConfigurationLoaderTest, RejectsUnsupportedVersionFile)
{
    RecordFormatTest(
        "equivalence-classes", "Check that the schema file with schema_version 2 is an unsupported version.");

    ExpectError(
        JsonConfigurationLoader{}.Load(std::string{kInvalidFilesDirectory} + "unsupported_schema_version.json"),
        ErrorCode::kUnsupportedConfigurationVersion);
}

/// @brief Replaces the file factory with a mock, to inject errors that a real file cannot give.
class JsonConfigurationLoaderFileFactoryTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        score::filesystem::IFileFactory::set_testing_instance(file_factory_);
    }

    void TearDown() override
    {
        score::filesystem::IFileFactory::restore_instance();
    }

    ::testing::StrictMock<score::filesystem::FileFactoryMock> file_factory_{};
};

TEST_F(JsonConfigurationLoaderFileFactoryTest, OpenErrorOfReadableFileIsInvalid)
{
    RecordFormatTest("fault-injection", "Check that an open error of a readable file is an invalid configuration.");
    const std::string path{WriteTemporaryFile("open_error.json", Configuration())};
    EXPECT_CALL(file_factory_, OpenRegularFile(::testing::_, ::testing::_))
        .WillOnce(::testing::Return(score::MakeUnexpected(score::filesystem::ErrorCode::kCouldNotOpenFileStream)));

    ExpectError(JsonConfigurationLoader{}.Load(path), ErrorCode::kInvalidConfiguration);
}

TEST_F(JsonConfigurationLoaderFileFactoryTest, StreamWithoutSizeIsInvalid)
{
    RecordFormatTest("fault-injection", "Check that a stream that cannot give its size is an invalid configuration.");
    EXPECT_CALL(file_factory_, OpenRegularFile(::testing::_, ::testing::_)).WillOnce([](auto&&, auto&&) {
        auto stream = std::make_unique<std::stringstream>(Configuration());
        stream->setstate(std::ios::failbit);
        return score::Result<std::unique_ptr<std::iostream>>{std::move(stream)};
    });

    ExpectError(JsonConfigurationLoader{}.Load("stream.json"), ErrorCode::kInvalidConfiguration);
}

}  // namespace
