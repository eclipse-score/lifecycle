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

/// @brief Path of the root value in the log messages.
const std::string_view kRootPath{"$"};

/// @brief Returns the path of member `key` of the value at `path`, e.g. `$.heartbeat_monitors`.
std::string MemberPath(const std::string_view path, const std::string_view key)
{
    return std::string{path} + "." + std::string{key};
}

/// @brief Returns the path of element `index` of the list at `path`, e.g. `$.heartbeat_monitors[1]`.
std::string ElementPath(const std::string_view path, const std::size_t index)
{
    return std::string{path} + "[" + std::to_string(index) + "]";
}

/// @brief Logs that the value at `path` breaks the schema and returns `kInvalidConfiguration`.
score::result::Error Invalid(const std::string_view path, const std::string_view reason) noexcept
{
    GetLogger().LogError() << "Configuration value" << ToLogString(path) << ToLogString(reason);
    return MakeError(ErrorCode::kInvalidConfiguration);
}

/// @brief Logs why the value at `path` was not read and returns `kInvalidConfiguration`.
/// `kKeyNotFound` gives "is required but missing", any other error gives `reason`.
score::result::Error
ReadFailure(const score::result::Error& error, const std::string_view path, const std::string_view reason) noexcept
{
    if (error == score::json::Error::kKeyNotFound)
    {
        return Invalid(path, "is required but missing");
    }

    return Invalid(path, reason);
}

/// @brief Returns whether `member`, a result of `GetAttribute`, failed because the object has no such key.
template <typename T>
bool IsAbsent(const score::Result<T>& member) noexcept
{
    return (!member.has_value()) && (member.error() == score::json::Error::kKeyNotFound);
}

/// @brief Returns the object at `path` after checking that it has only `keys` and every key of `required`.
score::Result<std::reference_wrapper<const Object>> ReadObject(
    const score::Result<std::reference_wrapper<const Object>>& object,
    const std::string_view path,
    const score::cpp::span<const std::string_view> keys,
    const score::cpp::span<const std::string_view> required)
{
    if (!object.has_value())
    {
        return score::MakeUnexpected<std::reference_wrapper<const Object>>(
            ReadFailure(object.error(), path, "is not an object"));
    }

    const Object& members{object.value().get()};
    for (const auto& member : members)
    {
        const std::string_view key{member.first.GetAsStringView()};
        if (std::find(keys.begin(), keys.end(), key) == keys.end())
        {
            return score::MakeUnexpected<std::reference_wrapper<const Object>>(
                Invalid(MemberPath(path, key), "is not a key of the schema"));
        }
    }

    for (const std::string_view key : required)
    {
        if (members.find(score::string_manipulation::StringComparisonAdaptor{key}) == members.cend())
        {
            return score::MakeUnexpected<std::reference_wrapper<const Object>>(
                Invalid(MemberPath(path, key), "is required but missing"));
        }
    }

    return object.value();
}

/// @brief Returns the string at `path`, as a view into the JSON value.
score::Result<std::string_view> ReadString(const score::Result<std::string_view>& text, const std::string_view path)
{
    if (!text.has_value())
    {
        return score::MakeUnexpected<std::string_view>(ReadFailure(text.error(), path, "is not a string"));
    }

    return text.value();
}

/// @brief Returns the integer at `path` as `T`.
/// Accepts a number with a fraction or an exponent if its value is integral.
/// Rejects a value outside `T`.
/// @note The caller reads a `Number`, because `Any::As<T>()` converts a JSON boolean to `T`.
template <typename T>
score::Result<T> ReadInteger(const score::Result<Number>& number, const std::string_view path)
{
    if (!number.has_value())
    {
        return score::MakeUnexpected<T>(ReadFailure(number.error(), path, "is not an integer"));
    }

    const score::Result<T> result{number.value().As<T>()};
    if (!result.has_value())
    {
        if (result.error() == score::json::Error::kOutOfRange)
        {
            return score::MakeUnexpected<T>(Invalid(path, "is out of range"));
        }

        return score::MakeUnexpected<T>(Invalid(path, "is not an integer"));
    }

    return result.value();
}

/// @brief Returns the time range at `path`, after checking that `min_ms` does not exceed `max_ms`.
score::Result<TimeRange> ReadTimeRange(
    const score::Result<std::reference_wrapper<const Object>>& value,
    const std::string_view path)
{
    const auto object = ReadObject(value, path, kTimeRangeKeys, kTimeRangeKeys);
    if (!object.has_value())
    {
        return score::MakeUnexpected<TimeRange>(object.error());
    }

    const auto min =
        ReadInteger<std::uint32_t>(GetAttribute<Number>(object.value(), "min_ms"), MemberPath(path, "min_ms"));
    if (!min.has_value())
    {
        return score::MakeUnexpected<TimeRange>(min.error());
    }

    const auto max =
        ReadInteger<std::uint32_t>(GetAttribute<Number>(object.value(), "max_ms"), MemberPath(path, "max_ms"));
    if (!max.has_value())
    {
        return score::MakeUnexpected<TimeRange>(max.error());
    }

    if (min.value() > max.value())
    {
        return score::MakeUnexpected<TimeRange>(Invalid(path, "has min_ms above max_ms"));
    }

    return TimeRange{std::chrono::milliseconds{min.value()}, std::chrono::milliseconds{max.value()}};
}

/// @brief Returns the cycle `key` of `root`, or an empty optional if `root` does not set it.
score::Result<std::optional<std::chrono::milliseconds>> ReadCycle(const Object& root, const std::string_view key)
{
    const auto value = GetAttribute<Number>(std::cref(root), key);
    if (IsAbsent(value))
    {
        return std::optional<std::chrono::milliseconds>{};
    }

    const std::string path{MemberPath(kRootPath, key)};
    const auto cycle = ReadInteger<std::uint32_t>(value, path);
    if (!cycle.has_value())
    {
        return score::MakeUnexpected<std::optional<std::chrono::milliseconds>>(cycle.error());
    }

    if (cycle.value() == 0U)
    {
        return score::MakeUnexpected<std::optional<std::chrono::milliseconds>>(Invalid(path, "is below the minimum 1"));
    }

    return std::optional<std::chrono::milliseconds>{std::chrono::milliseconds{cycle.value()}};
}

/// @brief Calls `parse(element, element_path)` for each element of the list at `path`, until one fails.
template <typename Parse>
score::Result<void>
ForEachElement(const score::Result<std::reference_wrapper<const List>>& list, const std::string_view path, Parse parse)
{
    if (!list.has_value())
    {
        return score::MakeUnexpected<void>(ReadFailure(list.error(), path, "is not a list"));
    }

    const List& elements{list.value().get()};
    std::size_t index{0U};
    for (const Any& element : elements)
    {
        const score::Result<void> result{parse(element, ElementPath(path, index))};
        if (!result.has_value())
        {
            return result;
        }

        ++index;
    }

    return {};
}

/// @brief Calls `parse(element, element_path)` for each element of the optional list `key` of `root`.
template <typename Parse>
score::Result<void> ForEachRootElement(const Object& root, const std::string_view key, Parse parse)
{
    const auto list = GetAttribute<List>(std::cref(root), key);
    if (IsAbsent(list))
    {
        return {};
    }

    return ForEachElement(list, MemberPath(kRootPath, key), parse);
}

/// @brief Adds the deadline at `path` to `monitor`.
score::Result<void> AddDeadline(const Any& value, const std::string_view path, DeadlineMonitorConfig& monitor)
{
    const auto object = ReadObject(value.As<Object>(), path, kDeadlineKeys, kDeadlineKeys);
    if (!object.has_value())
    {
        return score::MakeUnexpected<void>(object.error());
    }

    const auto tag = ReadString(GetAttribute<std::string_view>(object.value(), "tag"), MemberPath(path, "tag"));
    if (!tag.has_value())
    {
        return score::MakeUnexpected<void>(tag.error());
    }

    const auto range = ReadTimeRange(GetAttribute<Object>(object.value(), "range"), MemberPath(path, "range"));
    if (!range.has_value())
    {
        return score::MakeUnexpected<void>(range.error());
    }

    monitor.deadlines.push_back(DeadlineConfig{DeadlineTag{tag.value()}, range.value()});
    return {};
}

/// @brief Adds the deadline monitor at `path` to `config`.
score::Result<void> AddDeadlineMonitor(const Any& value, const std::string_view path, HealthMonitorConfig& config)
{
    const auto object = ReadObject(value.As<Object>(), path, kDeadlineMonitorKeys, kDeadlineMonitorKeys);
    if (!object.has_value())
    {
        return score::MakeUnexpected<void>(object.error());
    }

    const auto tag = ReadString(GetAttribute<std::string_view>(object.value(), "tag"), MemberPath(path, "tag"));
    if (!tag.has_value())
    {
        return score::MakeUnexpected<void>(tag.error());
    }

    DeadlineMonitorConfig monitor{MonitorTag{tag.value()}, {}};
    const score::Result<void> deadlines{ForEachElement(
        GetAttribute<List>(object.value(), "deadlines"),
        MemberPath(path, "deadlines"),
        [&monitor](const Any& element, const std::string_view element_path) {
            return AddDeadline(element, element_path, monitor);
        })};
    if (!deadlines.has_value())
    {
        return deadlines;
    }

    config.deadline_monitors.push_back(std::move(monitor));
    return {};
}

/// @brief Adds the logic monitor state at `path`, with its allowed states, to `monitor`.
score::Result<void> AddState(const Any& value, const std::string_view path, LogicMonitorConfig& monitor)
{
    const auto object = ReadObject(value.As<Object>(), path, kStateKeys, kStateKeys);
    if (!object.has_value())
    {
        return score::MakeUnexpected<void>(object.error());
    }

    const auto tag = ReadString(GetAttribute<std::string_view>(object.value(), "tag"), MemberPath(path, "tag"));
    if (!tag.has_value())
    {
        return score::MakeUnexpected<void>(tag.error());
    }

    std::vector<StateTag> allowed_states{};
    const score::Result<void> allowed{ForEachElement(
        GetAttribute<List>(object.value(), "allowed_states"),
        MemberPath(path, "allowed_states"),
        [&allowed_states](const Any& element, const std::string_view element_path) {
            const auto allowed_state = ReadString(element.As<std::string_view>(), element_path);
            if (!allowed_state.has_value())
            {
                return score::MakeUnexpected<void>(allowed_state.error());
            }

            score::cpp::ignore = allowed_states.emplace_back(allowed_state.value());
            return score::Result<void>{};
        })};
    if (!allowed.has_value())
    {
        return allowed;
    }

    monitor.states.push_back(StateNodeConfig{StateTag{tag.value()}, std::move(allowed_states)});
    return {};
}

/// @brief Adds the logic monitor at `path` to `config`.
score::Result<void> AddLogicMonitor(const Any& value, const std::string_view path, HealthMonitorConfig& config)
{
    const auto object = ReadObject(value.As<Object>(), path, kLogicMonitorKeys, kLogicMonitorKeys);
    if (!object.has_value())
    {
        return score::MakeUnexpected<void>(object.error());
    }

    const auto tag = ReadString(GetAttribute<std::string_view>(object.value(), "tag"), MemberPath(path, "tag"));
    if (!tag.has_value())
    {
        return score::MakeUnexpected<void>(tag.error());
    }

    const auto initial_state =
        ReadString(GetAttribute<std::string_view>(object.value(), "initial_state"), MemberPath(path, "initial_state"));
    if (!initial_state.has_value())
    {
        return score::MakeUnexpected<void>(initial_state.error());
    }

    LogicMonitorConfig monitor{MonitorTag{tag.value()}, StateTag{initial_state.value()}, {}};
    const score::Result<void> states{ForEachElement(
        GetAttribute<List>(object.value(), "states"),
        MemberPath(path, "states"),
        [&monitor](const Any& element, const std::string_view element_path) {
            return AddState(element, element_path, monitor);
        })};
    if (!states.has_value())
    {
        return states;
    }

    config.logic_monitors.push_back(std::move(monitor));
    return {};
}

/// @brief Returns the scheduling policy and priority at `path`.
score::Result<SchedulerParameters> ReadSchedulerParameters(
    const score::Result<std::reference_wrapper<const Object>>& value,
    const std::string_view path)
{
    // Same order as kSchedulingPolicies.
    constexpr std::array<SchedulerPolicy, kSchedulingPolicies.size()> kPolicies{
        {SchedulerPolicy::kOther, SchedulerPolicy::kFifo, SchedulerPolicy::kRoundRobin}};

    const auto object = ReadObject(value, path, kSchedulerParametersKeys, kSchedulerParametersKeys);
    if (!object.has_value())
    {
        return score::MakeUnexpected<SchedulerParameters>(object.error());
    }

    const std::string policy_path{MemberPath(path, "policy")};
    const auto policy_name = ReadString(GetAttribute<std::string_view>(object.value(), "policy"), policy_path);
    if (!policy_name.has_value())
    {
        return score::MakeUnexpected<SchedulerParameters>(policy_name.error());
    }

    const auto policy = std::find(kSchedulingPolicies.cbegin(), kSchedulingPolicies.cend(), policy_name.value());
    if (policy == kSchedulingPolicies.cend())
    {
        return score::MakeUnexpected<SchedulerParameters>(Invalid(policy_path, "is not OTHER, FIFO or RR"));
    }

    const auto priority =
        ReadInteger<std::int32_t>(GetAttribute<Number>(object.value(), "priority"), MemberPath(path, "priority"));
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

    const auto value = GetAttribute<Object>(std::cref(root), "thread_parameters");
    if (IsAbsent(value))
    {
        return {};
    }

    const std::string path{MemberPath(kRootPath, "thread_parameters")};
    const auto object = ReadObject(value, path, kThreadParametersKeys, {});
    if (!object.has_value())
    {
        return score::MakeUnexpected<void>(object.error());
    }

    ThreadParameters thread_parameters{};

    const auto scheduler_value = GetAttribute<Object>(object.value(), "scheduler_parameters");
    if (!IsAbsent(scheduler_value))
    {
        const auto scheduler_parameters =
            ReadSchedulerParameters(scheduler_value, MemberPath(path, "scheduler_parameters"));
        if (!scheduler_parameters.has_value())
        {
            return score::MakeUnexpected<void>(scheduler_parameters.error());
        }

        thread_parameters = std::move(thread_parameters).WithSchedulerParameters(scheduler_parameters.value());
    }

    const auto affinity_value = GetAttribute<List>(object.value(), "affinity");
    if (!IsAbsent(affinity_value))
    {
        std::vector<std::size_t> cpus{};
        const score::Result<void> affinity{ForEachElement(
            affinity_value,
            MemberPath(path, "affinity"),
            [&cpus](const Any& element, const std::string_view element_path) {
                const auto cpu = ReadInteger<std::uint32_t>(element.As<Number>(), element_path);
                if (!cpu.has_value())
                {
                    return score::MakeUnexpected<void>(cpu.error());
                }

                cpus.push_back(cpu.value());
                return score::Result<void>{};
            })};
        if (!affinity.has_value())
        {
            return affinity;
        }

        thread_parameters = std::move(thread_parameters).WithAffinity(cpus);
    }

    const auto stack_size_value = GetAttribute<Number>(object.value(), "stack_size");
    if (!IsAbsent(stack_size_value))
    {
        const auto stack_size = ReadInteger<std::uint64_t>(stack_size_value, MemberPath(path, "stack_size"));
        if (!stack_size.has_value())
        {
            return score::MakeUnexpected<void>(stack_size.error());
        }

        thread_parameters = std::move(thread_parameters).WithStackSize(static_cast<std::size_t>(stack_size.value()));
    }

    config.thread_parameters = std::move(thread_parameters);
    return {};
}

/// @brief Adds the heartbeat monitor at `path` to `config`.
score::Result<void> AddHeartbeatMonitor(const Any& value, const std::string_view path, HealthMonitorConfig& config)
{
    const auto object = ReadObject(value.As<Object>(), path, kHeartbeatMonitorKeys, kHeartbeatMonitorKeys);
    if (!object.has_value())
    {
        return score::MakeUnexpected<void>(object.error());
    }

    const auto tag = ReadString(GetAttribute<std::string_view>(object.value(), "tag"), MemberPath(path, "tag"));
    if (!tag.has_value())
    {
        return score::MakeUnexpected<void>(tag.error());
    }

    const auto range = ReadTimeRange(GetAttribute<Object>(object.value(), "range"), MemberPath(path, "range"));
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
        ForEachRootElement(root, "deadline_monitors", [&config](const Any& element, const std::string_view path) {
            return AddDeadlineMonitor(element, path, config);
        })};
    if (!deadline_monitors.has_value())
    {
        return deadline_monitors;
    }

    const score::Result<void> heartbeat_monitors{
        ForEachRootElement(root, "heartbeat_monitors", [&config](const Any& element, const std::string_view path) {
            return AddHeartbeatMonitor(element, path, config);
        })};
    if (!heartbeat_monitors.has_value())
    {
        return heartbeat_monitors;
    }

    return ForEachRootElement(root, "logic_monitors", [&config](const Any& element, const std::string_view path) {
        return AddLogicMonitor(element, path, config);
    });
}

/// @brief Checks `schema_version` of `root` before any other key.
/// A file of another version then gives `kUnsupportedConfigurationVersion` instead of a schema error.
score::Result<void> CheckSchemaVersion(const Object& root)
{
    const std::string path{MemberPath(kRootPath, "schema_version")};
    const auto version = ReadInteger<std::uint32_t>(GetAttribute<Number>(std::cref(root), "schema_version"), path);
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

/// @brief Logs that the file `file_name` is not a valid configuration file because of `reason`.
score::result::Error InvalidFile(const std::string_view file_name, const std::string_view reason) noexcept
{
    GetLogger().LogError() << "The configuration file" << ToLogString(file_name) << ToLogString(reason);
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
            return score::MakeUnexpected<std::string>(InvalidFile(file_name, "is not a regular file"));
        }

        // The open error has no errno, so ask the path for the reason.
        const auto access = score::os::Unistd::instance().access(path.CStr(), score::os::Unistd::AccessMode::kRead);
        if (!access.has_value())
        {
            return score::MakeUnexpected<std::string>(ReadError(file_name, access.error()));
        }

        return score::MakeUnexpected<std::string>(InvalidFile(file_name, "cannot be opened"));
    }

    std::istream& file{*stream.value()};
    score::cpp::ignore = file.seekg(0, std::ios::end);
    const std::streamoff size{file.tellg()};
    score::cpp::ignore = file.seekg(0, std::ios::beg);
    if (file.fail() || (size < 0))
    {
        return score::MakeUnexpected<std::string>(InvalidFile(file_name, "has no size"));
    }

    if (static_cast<std::size_t>(size) > score::json::JsonParser::kMaxFileSize)
    {
        GetLogger().LogError() << "The configuration file" << ToLogString(file_name) << "has" << size
                               << "bytes, the limit is" << score::json::JsonParser::kMaxFileSize;
        return score::MakeUnexpected<std::string>(MakeError(ErrorCode::kInvalidConfiguration));
    }

    // A file that grows after `tellg` is read only up to `size`, so the limit holds.
    std::string text(static_cast<std::size_t>(size), '\0');
    score::cpp::ignore = file.read(text.data(), static_cast<std::streamsize>(size));
    if (file.bad())
    {
        return score::MakeUnexpected<std::string>(InvalidFile(file_name, "cannot be read"));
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
        return score::MakeUnexpected<HealthMonitorConfig>(Invalid(kRootPath, "starts with a byte order mark"));
    }

    const score::Result<Any> root{score::json::JsonParser{}.FromBuffer(json)};
    if (!root.has_value())
    {
        return score::MakeUnexpected<HealthMonitorConfig>(Invalid(kRootPath, "is not valid JSON"));
    }

    const auto root_object = root.value().As<Object>();
    if (!root_object.has_value())
    {
        return score::MakeUnexpected<HealthMonitorConfig>(Invalid(kRootPath, "is not an object"));
    }

    const score::Result<void> version{CheckSchemaVersion(root_object.value().get())};
    if (!version.has_value())
    {
        return score::MakeUnexpected<HealthMonitorConfig>(version.error());
    }

    const auto keys = ReadObject(root_object, kRootPath, kRootKeys, kRootRequiredKeys);
    if (!keys.has_value())
    {
        return score::MakeUnexpected<HealthMonitorConfig>(keys.error());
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
