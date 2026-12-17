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

#include "score/health_monitor/src/cpp/internal/health_monitor_config.h"
#include "score/json/json_parser.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using namespace score::health_monitor::details;

namespace
{

using score::json::Any;
using score::json::List;
using score::json::Object;

/// @brief Schema file, relative to the main runfiles directory.
constexpr std::string_view kSchemaFile{"score/health_monitor/configuration/health_monitor_config_schema.json"};

/// @brief Parsed schema.
/// It outlives every reference that the helpers return.
const Any& Schema()
{
    static const Any schema{[]() {
        std::ifstream file{std::string{kSchemaFile}};
        std::stringstream text{};
        text << file.rdbuf();
        auto parsed = score::json::JsonParser{}.FromBuffer(text.str());
        EXPECT_TRUE(parsed.has_value()) << "cannot parse " << kSchemaFile;
        return parsed.has_value() ? std::move(parsed).value() : Any{};
    }()};
    return schema;
}

/// @brief Returns member `key` of `object`, or an empty object after a test failure.
const Object& ObjectAt(const Object& object, const std::string_view key)
{
    static const Object kEmpty{};
    const auto member = object.find(score::string_manipulation::StringComparisonAdaptor{key});
    if (member == object.cend())
    {
        ADD_FAILURE() << "the schema has no member " << key;
        return kEmpty;
    }

    const auto result = member->second.As<Object>();
    if (!result.has_value())
    {
        ADD_FAILURE() << "the schema member " << key << " is not an object";
        return kEmpty;
    }

    return result.value().get();
}

/// @brief Returns the strings of the list `key` of `object`, in order, or none if `object` has no such member.
std::vector<std::string> StringsAt(const Object& object, const std::string_view key)
{
    std::vector<std::string> strings{};
    const auto member = object.find(score::string_manipulation::StringComparisonAdaptor{key});
    if (member == object.cend())
    {
        return strings;
    }

    const auto list = member->second.As<List>();
    if (!list.has_value())
    {
        ADD_FAILURE() << "the schema member " << key << " is not a list";
        return strings;
    }

    for (const Any& element : list.value().get())
    {
        const auto text = element.As<std::string_view>();
        EXPECT_TRUE(text.has_value()) << "an element of " << key << " is not a string";
        strings.emplace_back(text.has_value() ? text.value() : std::string_view{});
    }

    return strings;
}

/// @brief Returns the integer `key` of `object`, or 0 after a test failure.
std::uint32_t IntegerAt(const Object& object, const std::string_view key)
{
    const auto member = object.find(score::string_manipulation::StringComparisonAdaptor{key});
    if (member == object.cend())
    {
        ADD_FAILURE() << "the schema has no member " << key;
        return 0U;
    }

    const auto value = member->second.As<std::uint32_t>();
    EXPECT_TRUE(value.has_value()) << "the schema member " << key << " is not an integer";
    return value.has_value() ? value.value() : 0U;
}

/// @brief Returns the property names of the schema object `object`.
std::set<std::string> PropertiesOf(const Object& object)
{
    std::set<std::string> names{};
    for (const auto& property : ObjectAt(object, "properties"))
    {
        names.emplace(property.first.GetAsStringView());
    }

    return names;
}

/// @brief Returns the required property names of the schema object `object`.
std::set<std::string> RequiredOf(const Object& object)
{
    const std::vector<std::string> required{StringsAt(object, "required")};
    return {required.cbegin(), required.cend()};
}

/// @brief Returns `keys` as a set, to compare with the schema regardless of order.
template <std::size_t N>
std::set<std::string> AsSet(const std::array<std::string_view, N>& keys)
{
    return {keys.cbegin(), keys.cend()};
}

/// @brief Returns the schema of property `key` of the schema object `object`.
const Object& PropertyOf(const Object& object, const std::string_view key)
{
    return ObjectAt(ObjectAt(object, "properties"), key);
}

/// @brief Returns the schema of the elements of the list property `key` of the schema object `object`.
const Object& ItemsOf(const Object& object, const std::string_view key)
{
    return ObjectAt(PropertyOf(object, key), "items");
}

/// @brief Records the test properties of a schema conformance test, which no requirement covers.
void RecordSchemaTest(const std::string& description)
{
    ::testing::Test::RecordProperty("TestType", "interface-test");
    ::testing::Test::RecordProperty("DerivationTechnique", "analysis-of-requirements");
    ::testing::Test::RecordProperty("Description", description);
}

const Object& Root()
{
    static const Object kEmpty{};
    const auto root = Schema().As<Object>();
    return root.has_value() ? root.value().get() : kEmpty;
}

}  // namespace

TEST(ConfigurationSchemaTest, RootKeysAndDefaultsMatchTheParser)
{
    RecordSchemaTest(
        "Check that the root keys, the schema version and the cycle defaults of the parser match the schema.");

    EXPECT_EQ(PropertiesOf(Root()), AsSet(kRootKeys));
    EXPECT_EQ(RequiredOf(Root()), std::set<std::string>{"schema_version"});
    EXPECT_EQ(IntegerAt(PropertyOf(Root(), "schema_version"), "minimum"), kSupportedSchemaVersion);
    EXPECT_EQ(IntegerAt(PropertyOf(Root(), "schema_version"), "maximum"), kSupportedSchemaVersion);
    const HealthMonitorConfig defaults{};
    EXPECT_EQ(
        std::chrono::milliseconds{IntegerAt(PropertyOf(Root(), "supervisor_api_cycle_ms"), "default")},
        defaults.supervisor_api_cycle);
    EXPECT_EQ(
        std::chrono::milliseconds{IntegerAt(PropertyOf(Root(), "internal_processing_cycle_ms"), "default")},
        defaults.internal_processing_cycle);
}

TEST(ConfigurationSchemaTest, ThreadParameterKeysMatchTheParser)
{
    RecordSchemaTest("Check that the thread parameter keys and scheduling policies of the parser match the schema.");

    const Object& thread_parameters{PropertyOf(Root(), "thread_parameters")};
    EXPECT_EQ(PropertiesOf(thread_parameters), AsSet(kThreadParametersKeys));
    EXPECT_TRUE(RequiredOf(thread_parameters).empty());

    const Object& scheduler_parameters{PropertyOf(thread_parameters, "scheduler_parameters")};
    EXPECT_EQ(PropertiesOf(scheduler_parameters), AsSet(kSchedulerParametersKeys));
    EXPECT_EQ(RequiredOf(scheduler_parameters), AsSet(kSchedulerParametersKeys));
    EXPECT_EQ(
        StringsAt(PropertyOf(scheduler_parameters, "policy"), "enum"),
        std::vector<std::string>(kSchedulingPolicies.cbegin(), kSchedulingPolicies.cend()));
}

TEST(ConfigurationSchemaTest, MonitorKeysMatchTheParser)
{
    RecordSchemaTest("Check that the monitor, deadline, state and time range keys of the parser match the schema.");

    const Object& deadline_monitor{ItemsOf(Root(), "deadline_monitors")};
    const Object& deadline{ItemsOf(deadline_monitor, "deadlines")};
    const Object& heartbeat_monitor{ItemsOf(Root(), "heartbeat_monitors")};
    const Object& logic_monitor{ItemsOf(Root(), "logic_monitors")};
    const Object& state{ItemsOf(logic_monitor, "states")};
    const Object& time_range{ObjectAt(ObjectAt(Root(), "$defs"), "time_range")};

    EXPECT_EQ(PropertiesOf(deadline_monitor), AsSet(kDeadlineMonitorKeys));
    EXPECT_EQ(RequiredOf(deadline_monitor), AsSet(kDeadlineMonitorKeys));
    EXPECT_EQ(PropertiesOf(deadline), AsSet(kDeadlineKeys));
    EXPECT_EQ(RequiredOf(deadline), AsSet(kDeadlineKeys));
    EXPECT_EQ(PropertiesOf(heartbeat_monitor), AsSet(kHeartbeatMonitorKeys));
    EXPECT_EQ(RequiredOf(heartbeat_monitor), AsSet(kHeartbeatMonitorKeys));
    EXPECT_EQ(PropertiesOf(logic_monitor), AsSet(kLogicMonitorKeys));
    EXPECT_EQ(RequiredOf(logic_monitor), AsSet(kLogicMonitorKeys));
    EXPECT_EQ(PropertiesOf(state), AsSet(kStateKeys));
    EXPECT_EQ(RequiredOf(state), AsSet(kStateKeys));
    EXPECT_EQ(PropertiesOf(time_range), AsSet(kTimeRangeKeys));
    EXPECT_EQ(RequiredOf(time_range), AsSet(kTimeRangeKeys));
}
