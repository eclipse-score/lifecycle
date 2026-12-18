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
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <utility>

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

/// @brief Strictly parses a whole decimal integer. Rejects empty input, trailing characters, a leading '+',
/// out of range values and (for unsigned types) negative numbers.
template <typename T>
std::optional<T> ParseInteger(const char* raw_value)
{
    const std::string_view text{raw_value};
    T value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size())
    {
        return std::nullopt;
    }
    return value;
}

/// @brief Converts a raw argument string to T.
/// @details Add specializations for further types.
/// @return The converted value, or std::nullopt if the string is not a valid T.
template <typename T>
std::optional<T> ConvertArg(const char* raw_value);

template <>
inline std::optional<int> ConvertArg<int>(const char* raw_value)
{
    return ParseInteger<int>(raw_value);
}

template <>
inline std::optional<std::string_view> ConvertArg<std::string_view>(const char* raw_value)
{
    return std::string_view{raw_value};
}

template <>
inline std::optional<std::uint64_t> ConvertArg<std::uint64_t>(const char* raw_value)
{
    return ParseInteger<std::uint64_t>(raw_value);
}

template <>
inline std::optional<std::uint32_t> ConvertArg<std::uint32_t>(const char* raw_value)
{
    return ParseInteger<std::uint32_t>(raw_value);
}

/// @brief The outcome of parsing: either all values (in the order of the options), or an error message.
template <typename... Types>
struct ParseResult
{
    std::optional<std::tuple<Types...>> values;
    std::string error;

    explicit operator bool() const
    {
        return values.has_value();
    }
};

/// @brief Parses the value of a single option. On an invalid value, records the first error and returns the default.
template <typename Opt>
typename Opt::type ParseOne(int argc, char** argv, std::string& error)
{
    if constexpr (std::is_same_v<typename Opt::type, bool>)
    {
        // For boolean flags, presence in the arguments evaluates to true
        return HasFlag(argc, argv, Opt::name);
    }
    else
    {
        // For other types, search for the associated value
        const char* raw_value = FindArg(argc, argv, Opt::name);
        if (raw_value == nullptr)
        {
            return Opt::default_value;
        }
        const std::optional<typename Opt::type> value = ConvertArg<typename Opt::type>(raw_value);
        if (!value.has_value())
        {
            if (error.empty())
            {
                error = "Invalid value '" + std::string{raw_value} + "' for " + std::string{Opt::name};
            }
            return Opt::default_value;
        }
        return *value;
    }
}

/// @brief Parses all given arguments, supporting both valued arguments and boolean flags.
/// @return A result holding all values in the order of the options, or an error message if any value is invalid
/// (e.g. not a number, or negative for an unsigned option).
///
/// Usage:
///   const auto parsed = TryParseArgs<HelpArg, PortArg>(argc, argv);
///   if (!parsed) { std::cerr << parsed.error << "\n"; return 1; }
///   const auto [help, port] = *parsed.values;
///
/// Option definitions:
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
template <typename... Opts>
ParseResult<typename Opts::type...> TryParseArgs(int argc, char** argv)
{
    std::string error;
    // Braced initialization evaluates left to right, so the first invalid option is the one reported
    std::tuple<typename Opts::type...> values{ParseOne<Opts>(argc, argv, error)...};
    if (!error.empty())
    {
        return {std::nullopt, std::move(error)};
    }
    return {std::move(values), {}};
}

/// @brief Like TryParseArgs, but prints the error and exits with status 1 if any value is invalid.
///
/// Usage:
///   auto [help, port] = ParseArgs<HelpArg, PortArg>(argc, argv);
template <typename... Opts>
std::tuple<typename Opts::type...> ParseArgs(int argc, char** argv)
{
    auto result = TryParseArgs<Opts...>(argc, argv);
    if (!result)
    {
        std::fprintf(stderr, "Error: %s\n", result.error.c_str());
        std::exit(EXIT_FAILURE);
    }
    return std::move(*result.values);
}

}  // namespace score::mw::lifecycle::test

#endif  // TESTS_UTILS_TEST_HELPER_ARG_PARSER_HPP
