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

#include <gtest/gtest.h>
#include <score/assert.hpp>

namespace
{

TEST(AssertionHandlerDeathTest, DebugAssertPrintsMessageAndAborts)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "explorative-testing");
    RecordProperty(
        "Description",
        "Verify that a failing SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE invokes the assertion handler "
        "and prints the condition, location, and message before aborting.");

    EXPECT_DEATH(
        { SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG_MESSAGE(false, "debug_assert_probe"); },
        "Assertion failed: false\n  Location: .*\n  Message: +debug_assert_probe");
}

TEST(AssertionHandlerDeathTest, DebugAssertWithoutMessagePrintsLocationAndAborts)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "explorative-testing");
    RecordProperty(
        "Description",
        "Verify that a failing SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG without a message invokes the assertion "
        "handler and prints the condition and location before aborting.");

    EXPECT_DEATH({ SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG(false); }, "Assertion failed: false\n  Location: ");
}

}  // namespace
