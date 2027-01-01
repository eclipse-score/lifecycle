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

#include "score/filesystem/error.h"
#include "score/filesystem/filestream/i_file_factory.h"
#include "score/filesystem/path.h"
#include "score/health_monitor/error.h"
#include "score/health_monitor/src/cpp/configuration/configuration_loader.h"
#include "score/health_monitor/src/cpp/internal/health_monitor_config.h"
#include "score/health_monitor/src/cpp/internal/log_string.h"
#include "score/health_monitor/src/cpp/internal/logger.h"
#include "score/health_monitor/tag.h"
#include "score/health_monitor/thread_parameters.h"
#include "score/health_monitor/time_range.h"
#include "score/json/any.h"
#include "score/json/error.h"
#include "score/json/json_parser.h"
#include "score/json/number.h"
#include "score/json/object.h"
#include "score/mw/log/log_stream.h"
#include "score/mw/log/log_types.h"
#include "score/mw/log/logger.h"
#include "score/os/errno.h"
#include "score/os/unistd.h"
#include "score/result/error.h"
#include "score/string_manipulation/string_comparison_adaptor.h"

#include <score/span.hpp>
#include <score/utility.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <ios>
#include <istream>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace score::health_monitor::details
{

namespace
{

using score::json::Any;
using score::json::GetAttribute;
using score::json::List;
using score::json::Number;
using score::json::Object;

/// @brief Logs why the value of `key` was not read and returns `kInvalidConfiguration`.
/// `kKeyNotFound` gives "is required but missing", any other error gives `reason`.
score::result::Error
ReadFailure(const score::result::Error& error, const std::string_view key, const std::string_view reason) noexcept
{
    if (error == score::json::Error::kKeyNotFound)
    {
        GetLogger().LogError() << "Configuration value" << ToLogString(key) << "is required but missing";
        return MakeError(ErrorCode::kInvalidConfiguration);
    }

    GetLogger().LogError() << "Configuration value" << ToLogString(key) << ToLogString(reason);
    return MakeError(ErrorCode::kInvalidConfiguration);
}

/// @brief Returns whether `object` has the member `key`, also if its value is `null`.
bool HasMember(const Object& object, const std::string_view key)
{
    return object.find(score::string_manipulation::StringComparisonAdaptor{key}) != object.cend();
}

/// @brief Checks that `object` has only `keys`.
score::Result<void> CheckKeys(const Object& object, const score::cpp::span<const std::string_view> keys)
{
    for (const auto& member : object)
    {
        const std::string_view key{member.first.GetAsStringView()};
        if (std::find(keys.begin(), keys.end(), key) == keys.end())
        {
            GetLogger().LogError() << "Configuration value" << ToLogString(key) << "is not a key of the schema";
            return score::MakeUnexpected(ErrorCode::kInvalidConfiguration);
        }
    }

    return {};
}

/// @brief Returns the object `key` of `object` after checking that it has only `keys`.
score::Result<std::reference_wrapper<const Object>>
ReadObject(const Object& object, const std::string_view key, const score::cpp::span<const std::string_view> keys)
{
    const auto member = GetAttribute<Object>(std::cref(object), key);
    if (!member.has_value())
    {
        return score::MakeUnexpected<std::reference_wrapper<const Object>>(
            ReadFailure(member.error(), key, "is not an object"));
    }

    const score::Result<void> known_keys{CheckKeys(member.value(), keys)};
    if (!known_keys.has_value())
    {
        return score::MakeUnexpected<std::reference_wrapper<const Object>>(known_keys.error());
    }

    return member.value();
}

/// @brief Returns the list `key` of `object`.
score::Result<std::reference_wrapper<const List>> ReadList(const Object& object, const std::string_view key)
{
    const auto list = GetAttribute<List>(std::cref(object), key);
    if (!list.has_value())
    {
        return score::MakeUnexpected<std::reference_wrapper<const List>>(
            ReadFailure(list.error(), key, "is not a list"));
    }

    return list.value();
}

/// @brief Returns the string `key` of `object`, as a view into the JSON value.
score::Result<std::string_view> ReadString(const Object& object, const std::string_view key)
{
    const auto text = GetAttribute<std::string_view>(std::cref(object), key);
    if (!text.has_value())
    {
        return score::MakeUnexpected<std::string_view>(ReadFailure(text.error(), key, "is not a string"));
    }

    return text.value();
}

/// @brief Returns the integer `key` of `object` as `T`.
/// Accepts a number with a fraction or an exponent if its value is integral and at most 2^53.
/// Rejects a value outside `T`.
template <typename T>
score::Result<T> ReadInteger(const Object& object, const std::string_view key)
{
    // Read a `Number`, because `GetAttribute<T>` converts a JSON boolean to `T`.
    const auto number = GetAttribute<Number>(std::cref(object), key);
    if (!number.has_value())
    {
        return score::MakeUnexpected<T>(ReadFailure(number.error(), key, "is not an integer"));
    }

    const score::Result<T> result{number.value().As<T>()};
    if (!result.has_value())
    {
        if (result.error() == score::json::Error::kOutOfRange)
        {
            GetLogger().LogError() << "Configuration value" << ToLogString(key) << "is out of range";
            return score::MakeUnexpected(ErrorCode::kInvalidConfiguration);
        }

        GetLogger().LogError() << "Configuration value" << ToLogString(key) << "is not an integer";
        return score::MakeUnexpected(ErrorCode::kInvalidConfiguration);
    }

    return result.value();
}

/// @brief Returns the time range `key` of `object`, after checking that `0 <= min_ms <= max_ms`.
score::Result<TimeRange> ReadTimeRange(const Object& object, const std::string_view key)
{
    const auto range = ReadObject(object, key, kTimeRangeKeys);
    if (!range.has_value())
    {
        return score::MakeUnexpected<TimeRange>(range.error());
    }

    const auto min = ReadInteger<std::int64_t>(range.value(), "min_ms");
    if (!min.has_value())
    {
        return score::MakeUnexpected<TimeRange>(min.error());
    }

    const auto max = ReadInteger<std::int64_t>(range.value(), "max_ms");
    if (!max.has_value())
    {
        return score::MakeUnexpected<TimeRange>(max.error());
    }

    const auto time_range =
        TimeRange::Create(std::chrono::milliseconds{min.value()}, std::chrono::milliseconds{max.value()});
    if (!time_range.has_value())
    {
        GetLogger().LogError() << "Configuration value" << ToLogString(key)
                               << "has a negative min_ms or min_ms above max_ms";
        return score::MakeUnexpected(ErrorCode::kInvalidConfiguration);
    }

    return time_range.value();
}

/// @brief Returns the cycle `key` of `root`, or an empty optional if `root` does not set it.
score::Result<std::optional<std::chrono::milliseconds>> ReadCycle(const Object& root, const std::string_view key)
{
    if (!HasMember(root, key))
    {
        return std::optional<std::chrono::milliseconds>{};
    }

    const auto cycle = ReadInteger<std::uint32_t>(root, key);
    if (!cycle.has_value())
    {
        return score::MakeUnexpected<std::optional<std::chrono::milliseconds>>(cycle.error());
    }

    if (cycle.value() == 0U)
    {
        GetLogger().LogError() << "Configuration value" << ToLogString(key) << "is below the minimum 1";
        return score::MakeUnexpected(ErrorCode::kInvalidConfiguration);
    }

    return std::optional<std::chrono::milliseconds>{std::chrono::milliseconds{cycle.value()}};
}

/// @brief Calls `parse(element)` for each object of the list `key` of `object`, until one fails.
/// Checks before each call that the element has only `keys`.
template <typename Parse>
score::Result<void> ForEachObject(
    const Object& object,
    const std::string_view key,
    const score::cpp::span<const std::string_view> keys,
    Parse parse)
{
    const auto list = ReadList(object, key);
    if (!list.has_value())
    {
        return score::MakeUnexpected<void>(list.error());
    }

    for (const Any& value : list.value().get())
    {
        const auto element = value.As<Object>();
        if (!element.has_value())
        {
            GetLogger().LogError() << "Configuration value" << ToLogString(key)
                                   << "has an element that is not an object";
            return score::MakeUnexpected(ErrorCode::kInvalidConfiguration);
        }

        const score::Result<void> known_keys{CheckKeys(element.value(), keys)};
        if (!known_keys.has_value())
        {
            return known_keys;
        }

        const score::Result<void> result{parse(element.value().get())};
        if (!result.has_value())
        {
            return result;
        }
    }

    return {};
}

/// @brief Does the same as `ForEachObject` for the optional list `key` of `root`.
template <typename Parse>
score::Result<void> ForEachRootObject(
    const Object& root,
    const std::string_view key,
    const score::cpp::span<const std::string_view> keys,
    Parse parse)
{
    if (!HasMember(root, key))
    {
        return {};
    }

    return ForEachObject(root, key, keys, parse);
}

/// @brief Adds the deadline `object` to `monitor`.
score::Result<void> AddDeadline(const Object& object, DeadlineMonitorConfig& monitor)
{
    const auto tag = ReadString(object, "tag");
    if (!tag.has_value())
    {
        return score::MakeUnexpected<void>(tag.error());
    }

    const auto range = ReadTimeRange(object, "range");
    if (!range.has_value())
    {
        return score::MakeUnexpected<void>(range.error());
    }

    monitor.deadlines.push_back(DeadlineConfig{DeadlineTag{tag.value()}, range.value()});
    return {};
}

/// @brief Adds the deadline monitor `object` to `config`.
score::Result<void> AddDeadlineMonitor(const Object& object, HealthMonitorConfig& config)
{
    const auto tag = ReadString(object, "tag");
    if (!tag.has_value())
    {
        return score::MakeUnexpected<void>(tag.error());
    }

    DeadlineMonitorConfig monitor{MonitorTag{tag.value()}, {}};
    const score::Result<void> deadlines{
        ForEachObject(object, "deadlines", kDeadlineKeys, [&monitor](const Object& deadline) {
            return AddDeadline(deadline, monitor);
        })};
    if (!deadlines.has_value())
    {
        return deadlines;
    }

    config.deadline_monitors.push_back(std::move(monitor));
    return {};
}

/// @brief Adds the logic monitor state `object`, with its allowed states, to `monitor`.
score::Result<void> AddState(const Object& object, LogicMonitorConfig& monitor)
{
    const auto tag = ReadString(object, "tag");
    if (!tag.has_value())
    {
        return score::MakeUnexpected<void>(tag.error());
    }

    const auto allowed_list = ReadList(object, "allowed_states");
    if (!allowed_list.has_value())
    {
        return score::MakeUnexpected<void>(allowed_list.error());
    }

    std::vector<StateTag> allowed_states{};
    for (const Any& element : allowed_list.value().get())
    {
        const auto allowed_state = element.As<std::string_view>();
        if (!allowed_state.has_value())
        {
            GetLogger().LogError() << "Configuration value allowed_states has an element that is not a string";
            return score::MakeUnexpected(ErrorCode::kInvalidConfiguration);
        }

        score::cpp::ignore = allowed_states.emplace_back(allowed_state.value());
    }

    monitor.states.push_back(StateNodeConfig{StateTag{tag.value()}, std::move(allowed_states)});
    return {};
}

/// @brief Adds the logic monitor `object` to `config`.
score::Result<void> AddLogicMonitor(const Object& object, HealthMonitorConfig& config)
{
    const auto tag = ReadString(object, "tag");
    if (!tag.has_value())
    {
        return score::MakeUnexpected<void>(tag.error());
    }

    const auto initial_state = ReadString(object, "initial_state");
    if (!initial_state.has_value())
    {
        return score::MakeUnexpected<void>(initial_state.error());
    }

    LogicMonitorConfig monitor{MonitorTag{tag.value()}, StateTag{initial_state.value()}, {}};
    const score::Result<void> states{ForEachObject(object, "states", kStateKeys, [&monitor](const Object& state) {
        return AddState(state, monitor);
    })};
    if (!states.has_value())
    {
        return states;
    }

    config.logic_monitors.push_back(std::move(monitor));
    return {};
}

/// @brief Returns the scheduling policy and priority of the object `key` of `object`.
score::Result<SchedulerParameters> ReadSchedulerParameters(const Object& object, const std::string_view key)
{
    // Same order as kSchedulingPolicies.
    constexpr std::array<SchedulerPolicy, kSchedulingPolicies.size()> kPolicies{
        {SchedulerPolicy::kOther, SchedulerPolicy::kFifo, SchedulerPolicy::kRoundRobin}};

    const auto parameters = ReadObject(object, key, kSchedulerParametersKeys);
    if (!parameters.has_value())
    {
        return score::MakeUnexpected<SchedulerParameters>(parameters.error());
    }

    const auto policy_name = ReadString(parameters.value(), "policy");
    if (!policy_name.has_value())
    {
        return score::MakeUnexpected<SchedulerParameters>(policy_name.error());
    }

    const auto policy = std::find(kSchedulingPolicies.cbegin(), kSchedulingPolicies.cend(), policy_name.value());
    if (policy == kSchedulingPolicies.cend())
    {
        GetLogger().LogError() << "Configuration value policy is not OTHER, FIFO or RR";
        return score::MakeUnexpected(ErrorCode::kInvalidConfiguration);
    }

    const auto priority = ReadInteger<std::int32_t>(parameters.value(), "priority");
    if (!priority.has_value())
    {
        return score::MakeUnexpected<SchedulerParameters>(priority.error());
    }

    const auto index = static_cast<std::size_t>(std::distance(kSchedulingPolicies.cbegin(), policy));
    return SchedulerParameters{kPolicies.at(index), priority.value()};
}

/// @brief Sets the thread parameters of `root` in `config`, if `root` has them.
score::Result<void> SetThreadParameters(const Object& root, HealthMonitorConfig& config)
{
    static_assert(sizeof(std::size_t) >= sizeof(std::uint64_t), "stack_size is a uint64 in the schema");

    if (!HasMember(root, "thread_parameters"))
    {
        return {};
    }

    const auto object = ReadObject(root, "thread_parameters", kThreadParametersKeys);
    if (!object.has_value())
    {
        return score::MakeUnexpected<void>(object.error());
    }

    ThreadParameters thread_parameters{};

    if (HasMember(object.value(), "scheduler_parameters"))
    {
        const auto scheduler_parameters = ReadSchedulerParameters(object.value(), "scheduler_parameters");
        if (!scheduler_parameters.has_value())
        {
            return score::MakeUnexpected<void>(scheduler_parameters.error());
        }

        thread_parameters = std::move(thread_parameters).WithSchedulerParameters(scheduler_parameters.value());
    }

    if (HasMember(object.value(), "affinity"))
    {
        const auto affinity = ReadList(object.value(), "affinity");
        if (!affinity.has_value())
        {
            return score::MakeUnexpected<void>(affinity.error());
        }

        std::vector<std::size_t> cpus{};
        for (const Any& element : affinity.value().get())
        {
            // Read a `Number`, because `Any::As<std::uint32_t>()` converts a JSON boolean.
            const auto number = element.As<Number>();
            if (!number.has_value())
            {
                GetLogger().LogError() << "Configuration value affinity has an element that is not an integer";
                return score::MakeUnexpected(ErrorCode::kInvalidConfiguration);
            }

            const auto cpu = number.value().get().As<std::uint32_t>();
            if (!cpu.has_value())
            {
                GetLogger().LogError() << "Configuration value affinity has an element that is not a uint32";
                return score::MakeUnexpected(ErrorCode::kInvalidConfiguration);
            }

            cpus.push_back(cpu.value());
        }

        thread_parameters = std::move(thread_parameters).WithAffinity(cpus);
    }

    if (HasMember(object.value(), "stack_size"))
    {
        const auto stack_size = ReadInteger<std::uint64_t>(object.value(), "stack_size");
        if (!stack_size.has_value())
        {
            return score::MakeUnexpected<void>(stack_size.error());
        }

        thread_parameters = std::move(thread_parameters).WithStackSize(static_cast<std::size_t>(stack_size.value()));
    }

    config.thread_parameters = std::move(thread_parameters);
    return {};
}

/// @brief Adds the heartbeat monitor `object` to `config`.
score::Result<void> AddHeartbeatMonitor(const Object& object, HealthMonitorConfig& config)
{
    const auto tag = ReadString(object, "tag");
    if (!tag.has_value())
    {
        return score::MakeUnexpected<void>(tag.error());
    }

    const auto range = ReadTimeRange(object, "range");
    if (!range.has_value())
    {
        return score::MakeUnexpected<void>(range.error());
    }

    config.heartbeat_monitors.push_back(HeartbeatMonitorConfig{MonitorTag{tag.value()}, range.value()});
    return {};
}

/// @brief Fills `config` from the members of `root` other than `schema_version`.
score::Result<void> FillConfig(const Object& root, HealthMonitorConfig& config)
{
    const auto supervisor_api_cycle = ReadCycle(root, "supervisor_api_cycle_ms");
    if (!supervisor_api_cycle.has_value())
    {
        return score::MakeUnexpected<void>(supervisor_api_cycle.error());
    }

    const auto internal_processing_cycle = ReadCycle(root, "internal_processing_cycle_ms");
    if (!internal_processing_cycle.has_value())
    {
        return score::MakeUnexpected<void>(internal_processing_cycle.error());
    }

    // A cycle that the file does not set keeps the default of HealthMonitorConfig.
    if (supervisor_api_cycle.value().has_value())
    {
        config.supervisor_api_cycle = supervisor_api_cycle.value().value();
    }

    if (internal_processing_cycle.value().has_value())
    {
        config.internal_processing_cycle = internal_processing_cycle.value().value();
    }

    const score::Result<void> thread_parameters{SetThreadParameters(root, config)};
    if (!thread_parameters.has_value())
    {
        return thread_parameters;
    }

    const score::Result<void> deadline_monitors{
        ForEachRootObject(root, "deadline_monitors", kDeadlineMonitorKeys, [&config](const Object& monitor) {
            return AddDeadlineMonitor(monitor, config);
        })};
    if (!deadline_monitors.has_value())
    {
        return deadline_monitors;
    }

    const score::Result<void> heartbeat_monitors{
        ForEachRootObject(root, "heartbeat_monitors", kHeartbeatMonitorKeys, [&config](const Object& monitor) {
            return AddHeartbeatMonitor(monitor, config);
        })};
    if (!heartbeat_monitors.has_value())
    {
        return heartbeat_monitors;
    }

    return ForEachRootObject(root, "logic_monitors", kLogicMonitorKeys, [&config](const Object& monitor) {
        return AddLogicMonitor(monitor, config);
    });
}

/// @brief Checks `schema_version` of `root` before any other key.
/// A file of another version then gives `kUnsupportedConfigurationVersion` instead of a schema error.
score::Result<void> CheckSchemaVersion(const Object& root)
{
    const auto version = ReadInteger<std::uint32_t>(root, "schema_version");
    if (!version.has_value())
    {
        return score::MakeUnexpected<void>(version.error());
    }

    if (version.value() != kSupportedSchemaVersion)
    {
        GetLogger().LogError() << "Configuration schema_version" << version.value() << "is not supported, expected"
                               << kSupportedSchemaVersion;
        return score::MakeUnexpected(ErrorCode::kUnsupportedConfigurationVersion);
    }

    return {};
}

/// @brief Logs that the file `file_name` cannot be read because of `error`.
/// @return `kConfigFileNotFound` or `kConfigFilePermissionDenied` for the matching errno, else `kInvalidConfiguration`.
score::result::Error ReadError(const std::string_view file_name, const score::os::Error& error) noexcept
{
    GetLogger().LogError() << "Cannot read the configuration file" << ToLogString(file_name) << ", errno"
                           << error.GetOsDependentErrorCode();
    if ((error == score::os::Error::Code::kNoSuchFileOrDirectory) || (error == score::os::Error::Code::kNotADirectory))
    {
        return MakeError(ErrorCode::kConfigFileNotFound);
    }

    if (error == score::os::Error::Code::kPermissionDenied)
    {
        return MakeError(ErrorCode::kConfigFilePermissionDenied);
    }

    return MakeError(ErrorCode::kInvalidConfiguration);
}

/// @brief Reads all of the regular file `file_name` as text.
/// Rejects a file that is larger than `score::json::JsonParser::kMaxFileSize`.
score::Result<std::string> ReadFile(const std::string_view file_name) noexcept
{
    const score::filesystem::Path path{std::string{file_name}};
    const auto stream =
        score::filesystem::IFileFactory::instance().OpenRegularFile(path, std::ios::in | std::ios::binary);
    if (!stream.has_value())
    {
        if (stream.error() == score::filesystem::ErrorCode::kNotARegularFile)
        {
            GetLogger().LogError() << "The configuration file" << ToLogString(file_name) << "is not a regular file";
            return score::MakeUnexpected(ErrorCode::kInvalidConfiguration);
        }

        // The open error has no errno, so ask the path for the reason.
        const auto access = score::os::Unistd::instance().access(path.CStr(), score::os::Unistd::AccessMode::kRead);
        if (!access.has_value())
        {
            return score::MakeUnexpected<std::string>(ReadError(file_name, access.error()));
        }

        GetLogger().LogError() << "The configuration file" << ToLogString(file_name) << "cannot be opened";
        return score::MakeUnexpected(ErrorCode::kInvalidConfiguration);
    }

    std::istream& file{*stream.value()};
    score::cpp::ignore = file.seekg(0, std::ios::end);
    const std::streamoff size{file.tellg()};
    score::cpp::ignore = file.seekg(0, std::ios::beg);
    if (file.fail() || (size < 0))
    {
        GetLogger().LogError() << "The configuration file" << ToLogString(file_name) << "has no size";
        return score::MakeUnexpected(ErrorCode::kInvalidConfiguration);
    }

    if (static_cast<std::size_t>(size) > score::json::JsonParser::kMaxFileSize)
    {
        GetLogger().LogError() << "The configuration file" << ToLogString(file_name) << "has" << size
                               << "bytes, the limit is" << score::json::JsonParser::kMaxFileSize;
        return score::MakeUnexpected<std::string>(MakeError(ErrorCode::kInvalidConfiguration));
    }

    // A file that grows after `tellg` is read only up to `size`, so the limit holds.
    std::string text(static_cast<std::size_t>(size), '\0');
    // codeql[c/cert/strings-has-sufficient-space-for-the-null-terminator] codeql[cpp/cert/operation-may-not-null-terminate-c-style-string-cert] False positive: `text` is a `std::string` of `size` characters, which keeps its own null terminator.
    score::cpp::ignore = file.read(text.data(), static_cast<std::streamsize>(size));
    if (file.bad())
    {
        GetLogger().LogError() << "The configuration file" << ToLogString(file_name) << "cannot be read";
        return score::MakeUnexpected(ErrorCode::kInvalidConfiguration);
    }

    text.resize(static_cast<std::size_t>(file.gcount()));
    return text;
}

/// @brief Parses `json` into a configuration.
/// The configuration copies every tag, so `json` need not outlive the call.
score::Result<HealthMonitorConfig> Parse(const std::string_view json) noexcept
{
    // The JSON parser skips a byte order mark, while JSON forbids it and the build-time validation rejects it.
    constexpr std::string_view kByteOrderMark{"\xEF\xBB\xBF"};
    if (json.substr(0U, kByteOrderMark.size()) == kByteOrderMark)
    {
        GetLogger().LogError() << "Configuration value root starts with a byte order mark";
        return score::MakeUnexpected(ErrorCode::kInvalidConfiguration);
    }

    const score::Result<Any> root{score::json::JsonParser{}.FromBuffer(json)};
    if (!root.has_value())
    {
        GetLogger().LogError() << "Configuration value root is not valid JSON";
        return score::MakeUnexpected(ErrorCode::kInvalidConfiguration);
    }

    const auto root_object = root.value().As<Object>();
    if (!root_object.has_value())
    {
        GetLogger().LogError() << "Configuration value root is not an object";
        return score::MakeUnexpected(ErrorCode::kInvalidConfiguration);
    }

    const score::Result<void> version{CheckSchemaVersion(root_object.value().get())};
    if (!version.has_value())
    {
        return score::MakeUnexpected<HealthMonitorConfig>(version.error());
    }

    const score::Result<void> known_keys{CheckKeys(root_object.value(), kRootKeys)};
    if (!known_keys.has_value())
    {
        return score::MakeUnexpected<HealthMonitorConfig>(known_keys.error());
    }

    // The configuration copies every tag, so it does not refer to `root`, which is destroyed on return.
    HealthMonitorConfig config{};
    const score::Result<void> filled{FillConfig(root_object.value().get(), config)};
    if (!filled.has_value())
    {
        return score::MakeUnexpected<HealthMonitorConfig>(filled.error());
    }

    return config;
}

}  // namespace

score::Result<HealthMonitorConfig> JsonConfigurationLoader::Load(const std::string_view file_name) const noexcept
{
    const score::Result<std::string> json{ReadFile(file_name)};
    if (!json.has_value())
    {
        return score::MakeUnexpected<HealthMonitorConfig>(json.error());
    }

    score::Result<HealthMonitorConfig> config{Parse(json.value())};
    if (!config.has_value())
    {
        GetLogger().LogError() << "The configuration file" << ToLogString(file_name) << "is not valid";
    }

    return config;
}

}  // namespace score::health_monitor::details
