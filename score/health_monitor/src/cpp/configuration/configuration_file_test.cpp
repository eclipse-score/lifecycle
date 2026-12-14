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
#include "score/health_monitor/src/cpp/configuration/configuration_file.h"

#include "score/health_monitor/error.h"
#include "score/health_monitor/health_monitor.h"
#include "score/health_monitor/src/cpp/internal/health_monitor_config.h"
#include "score/health_monitor/src/cpp/internal/health_monitor_impl.h"
#include "score/health_monitor/src/cpp/internal/test_helpers.h"
#include "score/health_monitor/supervisor_client.h"
#include "score/health_monitor/tag.h"
#include "score/os/time.h"

#include <gtest/gtest.h>

#include <unistd.h>
#include <fstream>
#include <initializer_list>
#include <ios>
#include <memory>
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

/// @brief Directory of the configuration files that the schema rejects, relative to the main runfiles directory.
constexpr std::string_view kInvalidFilesDirectory{"scripts/config_mapping/tests/health_monitor/invalid/"};

/// @brief Valid configuration with one heartbeat monitor "hb".
constexpr std::string_view kMinimalConfiguration{
    R"({"schema_version":1,"heartbeat_monitors":[{"tag":"hb","range":{"min_ms":100,"max_ms":200}}]})"};

/// @brief Writes `content` to the file `name` in the test temporary directory and returns its path.
std::string WriteTemporaryFile(const std::string& name, const std::string_view content)
{
    const std::string path{::testing::TempDir() + name};
    std::ofstream file{path, std::ios::trunc};
    file << content;
    return path;
}

/// @brief Creates the health monitor from `config`.
score::Result<std::unique_ptr<HealthMonitorImpl>> Create(HealthMonitorConfig&& config)
{
    return HealthMonitorImpl::Create(std::move(config), SupervisorClient::Create(), score::os::Time::instance());
}

TEST(ConfigurationFileTest, LoadsSchemaExample)
{
    RecordFormatTest(
        "equivalence-classes", "Check that the example configuration of the schema creates every monitor.");
    if (::sysconf(_SC_NPROCESSORS_ONLN) < 2)
    {
        GTEST_SKIP() << "The example sets the affinity to CPUs 0 and 1.";
    }

    score::Result<HealthMonitorConfig> config{
        LoadConfigurationFile("score/health_monitor/configuration/example/health_monitor_config.json")};
    ASSERT_TRUE(config.has_value());
    auto health_monitor = Create(*std::move(config));

    ASSERT_TRUE(health_monitor.has_value());
    EXPECT_TRUE(health_monitor.value()->GetDeadlineMonitor(MonitorTagView{"ControlLoopDeadlines"}).has_value());
    EXPECT_TRUE(health_monitor.value()->GetDeadlineMonitor(MonitorTagView{"CommunicationDeadlines"}).has_value());
    EXPECT_TRUE(health_monitor.value()->GetHeartbeatMonitor(MonitorTagView{"PlannerHeartbeat"}).has_value());
    EXPECT_TRUE(health_monitor.value()->GetHeartbeatMonitor(MonitorTagView{"WorkerHeartbeat"}).has_value());
    EXPECT_TRUE(health_monitor.value()->GetLogicMonitor(MonitorTagView{"OperationModeFlow"}).has_value());
}

class SchemaInvalidFileTest : public ::testing::TestWithParam<std::string_view>
{
};

TEST_P(SchemaInvalidFileTest, IsAnInvalidConfiguration)
{
    RecordFormatTest("equivalence-classes", "Check that a file that the schema rejects is an invalid configuration.");

    ExpectError(
        LoadConfigurationFile(std::string{kInvalidFilesDirectory} + std::string{GetParam()}),
        ErrorCode::kInvalidConfiguration);
}

INSTANTIATE_TEST_SUITE_P(
    ConfigurationFileTest,
    SchemaInvalidFileTest,
    ::testing::Values(
        "missing_max_ms.json",
        "missing_min_ms.json",
        "missing_monitor_tag.json",
        "missing_schema_version.json",
        "unknown_key.json"));

TEST(ConfigurationFileTest, RejectsUnsupportedVersionFile)
{
    RecordFormatTest(
        "equivalence-classes", "Check that the schema file with schema_version 2 is an unsupported version.");

    ExpectError(
        LoadConfigurationFile(std::string{kInvalidFilesDirectory} + "unsupported_schema_version.json"),
        ErrorCode::kUnsupportedConfigurationVersion);
}

TEST(ConfigurationFileTest, LoadsJsonExtension)
{
    RecordFormatTest("equivalence-classes", "Check that a file with the extension .json is loaded as JSON.");

    const score::Result<HealthMonitorConfig> config{
        LoadConfigurationFile(WriteTemporaryFile("extension.json", kMinimalConfiguration))};

    ASSERT_TRUE(config.has_value());
    EXPECT_EQ(config.value().heartbeat_monitors.size(), 1U);
}

TEST(ConfigurationFileTest, RejectsFlatBuffersExtension)
{
    RecordFormatTest(
        "equivalence-classes", "Check that a file with the FlatBuffers extension .bin is an invalid configuration.");

    ExpectError(
        LoadConfigurationFile(WriteTemporaryFile("extension.bin", kMinimalConfiguration)),
        ErrorCode::kInvalidConfiguration);
}

TEST(ConfigurationFileTest, RejectsOtherExtensions)
{
    RecordFormatTest(
        "equivalence-classes", "Check that a file with an extension other than .json is an invalid configuration.");

    for (const std::string& name : std::initializer_list<std::string>{"extension.txt", "extension.fbs", "extension"})
    {
        SCOPED_TRACE(name);
        ExpectError(
            LoadConfigurationFile(WriteTemporaryFile(name, kMinimalConfiguration)), ErrorCode::kInvalidConfiguration);
    }
}

TEST(ConfigurationFileTest, ChecksExtensionBeforeFile)
{
    RecordFormatTest(
        "equivalence-classes", "Check that a missing file with the extension .txt is an invalid configuration.");

    ExpectError(LoadConfigurationFile(::testing::TempDir() + "absent.txt"), ErrorCode::kInvalidConfiguration);
}

}  // namespace
