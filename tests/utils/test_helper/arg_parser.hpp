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
#ifndef TESTS_UTILS_TEST_HELPER_ARG_PARSER_HPP
#define TESTS_UTILS_TEST_HELPER_ARG_PARSER_HPP

#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <system_error>
#include <tuple>
#include <type_traits>

namespace score::mw::lifecycle::test
{

/// @brief Returns the `value` from "--name value" or "--name=value", nullptr if absent.
inline const char* FindArg(int argc, char** argv, std::string_view name)
{
    for (int i = 1; i < argc; ++i)
    {
        const std::string_view arg{argv[i]};
        // --name value
        const bool flag_provided = arg == name;
        const bool value_provided = i + 1 < argc;
        if (flag_provided && value_provided)
        {
            return argv[i + 1];
        }
        // --name=value
        const bool flag_is_substr = arg.size() > name.size() && arg.substr(0, name.size()) == name;
        // The short-circuit is load bearing: indexing at name.size() is only in bounds once `arg`
        // is known to be longer than `name` (std::string_view::operator[] at size() is UB).
        const bool eq_at_end = flag_is_substr && arg[name.size()] == '=';
        if (eq_at_end)
        {
            return argv[i] + name.size() + 1;
        }
    }
    return nullptr;
}

/// @brief Checks if a standalone boolean flag (like "--help") is present in the arguments.
inline bool HasFlag(int argc, char** argv, std::string_view name)
{
    for (int i = 1; i < argc; ++i)
    {
        if (argv[i] == name)
        {
            return true;
        }
    }
    return false;
}

/// @brief Converts a raw argument string to T.
/// @details Add specializations for further types.
template <typename T>
T ConvertArg(const char* raw_value);

template <>
inline int ConvertArg<int>(const char* raw_value)
{
    return std::atoi(raw_value);
}

template <>
inline std::string_view ConvertArg<std::string_view>(const char* raw_value)
{
    return std::string_view{raw_value};
}

template <>
inline std::uint64_t ConvertArg<std::uint64_t>(const char* raw_value)
{
    return std::strtoull(raw_value, nullptr, 10);
}

template <>
inline std::uint32_t ConvertArg<std::uint32_t>(const char* raw_value)
{
    return static_cast<std::uint32_t>(std::strtoul(raw_value, nullptr, 10));
}

template <>
inline std::int64_t ConvertArg<std::int64_t>(const char* raw_value)
{
    std::string_view sv(raw_value);
    std::int64_t i = -1;
    auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), i);

    // For error cases, i will not not be modified,
    // so we return -1
    if (ec == std::errc::result_out_of_range)
    {
        std::cerr << "Number out of range\n";
    }
    else if (ec != std::errc() || ptr != (sv.data() + sv.size()))
    {
        std::cerr << "Invalid number format\n";
    }

    return i;
}

/// @brief Parses all given arguments, supporting both valued arguments and boolean flags.
///
/// Usage:
///   struct HelpArg
///   {
///       static constexpr std::string_view name = "--help";
///       using type = bool;
///   };
///
///   struct PortArg
///   {
///       static constexpr std::string_view name = "--port";
///       using type = int;
///       static constexpr type default_value = 8080;
///   };
///
///   auto [help, port] = ParseArgs<HelpArg, PortArg>(argc, argv);
template <typename... Opts>
std::tuple<typename Opts::type...> ParseArgs(int argc, char** argv)
{
    return std::tuple<typename Opts::type...>{[&] {
        if constexpr (std::is_same_v<typename Opts::type, bool>)
        {
            // For boolean flags, presence in the arguments evaluates to true
            return HasFlag(argc, argv, Opts::name);
        }
        else
        {
            // For other types, search for the associated value
            const char* raw_value = FindArg(argc, argv, Opts::name);
            if (raw_value == nullptr)
            {
                return Opts::default_value;
            }
            return ConvertArg<typename Opts::type>(raw_value);
        }
    }()...};
}

}  // namespace score::mw::lifecycle::test

#endif  // TESTS_UTILS_TEST_HELPER_ARG_PARSER_HPP
