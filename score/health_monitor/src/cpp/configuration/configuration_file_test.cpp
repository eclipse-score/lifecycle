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

}  // namespace
