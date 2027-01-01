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

#include "score/health_monitor/time_range.h"

#include "score/health_monitor/error.h"
#include "score/health_monitor/src/cpp/internal/test_helpers.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <ratio>
#include <type_traits>

using namespace score::health_monitor;
using namespace score::health_monitor::details;
using std::chrono::milliseconds;

TEST(TimeRangeTest, ReturnsMinAndMaxInMilliseconds)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__time_granularity");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that a range keeps its minimum and maximum as whole milliseconds.");

    const auto range = TimeRange::Create(milliseconds{10}, milliseconds{250});

    ASSERT_TRUE(range.has_value());
    EXPECT_EQ(range.value().Min(), milliseconds{10});
    EXPECT_EQ(range.value().Max(), milliseconds{250});
}

TEST(TimeRangeTest, MinEqualToMaxIsAllowed)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_time_range");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that a range whose minimum equals its maximum is accepted.");

    const auto range = TimeRange::Create(milliseconds{42}, milliseconds{42});

    ASSERT_TRUE(range.has_value());
    EXPECT_EQ(range.value().Min(), milliseconds{42});
    EXPECT_EQ(range.value().Max(), milliseconds{42});
}

TEST(TimeRangeTest, ZeroRangeIsAllowed)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that a range of zero to zero milliseconds is accepted.");

    const auto range = TimeRange::Create(milliseconds{0}, milliseconds{0});

    ASSERT_TRUE(range.has_value());
    EXPECT_EQ(range.value().Min(), milliseconds{0});
    EXPECT_EQ(range.value().Max(), milliseconds{0});
}

TEST(TimeRangeTest, ValuesAbove32BitAreKept)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__time_granularity");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that millisecond values above 32 bits are kept without truncation.");

    const std::int64_t kBeyond32Bit{(std::int64_t{1} << 32) + 5};
    const auto range = TimeRange::Create(milliseconds{kBeyond32Bit}, milliseconds{kBeyond32Bit + 1});

    ASSERT_TRUE(range.has_value());
    EXPECT_EQ(range.value().Min(), milliseconds{kBeyond32Bit});
    EXPECT_EQ(range.value().Max(), milliseconds{kBeyond32Bit + 1});
}

TEST(TimeRangeTest, CopyKeepsBounds)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that a copy of a range has the same minimum and maximum as the original.");

    const TimeRange original{MakeRange(milliseconds{10}, milliseconds{250})};
    const TimeRange copy{original};

    EXPECT_EQ(copy.Min(), original.Min());
    EXPECT_EQ(copy.Max(), original.Max());
}

TEST(TimeRangeTest, SubMillisecondValuesDoNotCompile)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_sub_ms");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Check that a range cannot be created from microseconds or fractional milliseconds, so a value that is not a "
        "whole number of milliseconds is rejected at compile time instead of being truncated.");

    using Create = decltype(&TimeRange::Create);
    static_assert(std::is_invocable<Create, milliseconds, milliseconds>::value, "Whole milliseconds must be accepted.");
    static_assert(
        std::is_invocable<Create, std::chrono::seconds, std::chrono::seconds>::value,
        "Coarser units convert to whole milliseconds and must be accepted.");
    static_assert(
        !std::is_invocable<Create, std::chrono::microseconds, std::chrono::microseconds>::value,
        "Microseconds must not convert to milliseconds.");
    static_assert(
        !std::is_invocable<
            Create,
            std::chrono::duration<double, std::milli>,
            std::chrono::duration<double, std::milli>>::value,
        "Fractional milliseconds must not convert to milliseconds.");
}

TEST(TimeRangeTest, CreateIsNoexcept)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_time_range");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty("Description", "Check that Create does not throw, and reports an invalid range as an error.");

    static_assert(
        std::is_nothrow_invocable<decltype(&TimeRange::Create), milliseconds, milliseconds>::value,
        "Create must be noexcept.");
}

TEST(TimeRangeTest, MinAboveMaxIsRejected)
{
    RecordProperty("PartiallyVerifies", "comp_req__health_monitor__cfg_time_range");
    RecordProperty("TestType", "fault-injection");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty(
        "Description", "Check that a minimum one millisecond above the maximum fails with kInvalidArgument.");

    ExpectError(TimeRange::Create(milliseconds{11}, milliseconds{10}), ErrorCode::kInvalidArgument);
}

TEST(TimeRangeTest, NegativeMinIsRejected)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Check that a negative minimum fails with kInvalidArgument.");

    ExpectError(TimeRange::Create(milliseconds{-1}, milliseconds{10}), ErrorCode::kInvalidArgument);
}

TEST(TimeRangeTest, NegativeMaxIsRejected)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Check that a negative maximum fails with kInvalidArgument.");

    ExpectError(TimeRange::Create(milliseconds{-2}, milliseconds{-1}), ErrorCode::kInvalidArgument);
}

TEST(TimeRangeTest, NegativeMinEqualToMaxIsRejected)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty(
        "Description",
        "Check that a negative minimum equal to the maximum fails with kInvalidArgument, although the minimum is not "
        "above the maximum.");

    ExpectError(TimeRange::Create(milliseconds{-1}, milliseconds{-1}), ErrorCode::kInvalidArgument);
}

// The tests below use the deprecated constructor on purpose.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"

TEST(TimeRangeTest, DeprecatedConstructorKeepsBounds)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "equivalence-classes");
    RecordProperty("Description", "Check that the deprecated constructor keeps the minimum and maximum.");

    const TimeRange range{milliseconds{10}, milliseconds{250}};

    EXPECT_EQ(range.Min(), milliseconds{10});
    EXPECT_EQ(range.Max(), milliseconds{250});
}

TEST(TimeRangeDeathTest, DeprecatedConstructorMinAboveMaxAborts)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty(
        "Description", "Check that the deprecated constructor aborts on a minimum one millisecond above the maximum.");

    EXPECT_DEATH((TimeRange{milliseconds{11}, milliseconds{10}}), "");
}

TEST(TimeRangeDeathTest, DeprecatedConstructorNegativeMinAborts)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Check that the deprecated constructor aborts on a negative minimum.");

    EXPECT_DEATH((TimeRange{milliseconds{-1}, milliseconds{10}}), "");
}

TEST(TimeRangeDeathTest, DeprecatedConstructorNegativeMaxAborts)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "error-guessing");
    RecordProperty("Description", "Check that the deprecated constructor aborts on a negative maximum.");

    EXPECT_DEATH((TimeRange{milliseconds{-2}, milliseconds{-1}}), "");
}

#pragma GCC diagnostic pop
