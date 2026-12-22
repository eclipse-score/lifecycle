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

#include <cstdlib>
#include <stdexcept>
#include <utility>

#include "score/mw/lifecycle/alive.h"

namespace score::mw::lifecycle
{

class AliveTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        RecordProperty("TestType", "interface-test");
        RecordProperty("DerivationTechnique", "explorative-testing");
        setenv("LCM_ALIVE_INTERFACE_PATH", "nonexistent_ipc_path", 1);
    }
};

TEST_F(AliveTest, SecondInstanceThrows)
{
    RecordProperty("Description", "Creating a second Alive instance within the same process throws.");

    Alive first{"first"};
    EXPECT_THROW(Alive{"second"}, std::runtime_error);
}

TEST_F(AliveTest, NewInstanceAllowedAfterDestruction)
{
    RecordProperty("Description", "A new Alive instance can be created once the previous one is destroyed.");

    {
        Alive first{"first"};
    }
    EXPECT_NO_THROW(Alive{"second"});
}

TEST_F(AliveTest, FailedConstructionDoesNotOccupyInstanceSlot)
{
    RecordProperty("Description", "A failed Alive construction does not prevent creating an instance afterwards.");

    unsetenv("LCM_ALIVE_INTERFACE_PATH");
    EXPECT_THROW(Alive{"failing"}, std::runtime_error);

    setenv("LCM_ALIVE_INTERFACE_PATH", "nonexistent_ipc_path", 1);
    EXPECT_NO_THROW(Alive{"second"});
}

TEST_F(AliveTest, MoveConstructionKeepsSingleInstance)
{
    RecordProperty("Description", "Moving an Alive instance transfers the instance slot to the new object.");

    Alive first{"first"};
    Alive moved{std::move(first)};
    EXPECT_THROW(Alive{"second"}, std::runtime_error);
}

TEST_F(AliveTest, MoveAssignmentReleasesOverwrittenInstance)
{
    RecordProperty("Description", "Move assignment releases the slot of the instance that gets overwritten.");

    Alive target{"target"};
    {
        Alive source{std::move(target)};
        target = std::move(source);
    }
    EXPECT_THROW(Alive{"second"}, std::runtime_error);
}

TEST_F(AliveTest, CInterfaceReturnsNullForSecondInstance)
{
    RecordProperty("Description", "The C interface returns NULL when a second Alive instance is requested.");

    void* first = score_lcm_alive_initialize("first");
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(score_lcm_alive_initialize("second"), nullptr);
    score_lcm_alive_deinitialize(first);

    void* third = score_lcm_alive_initialize("third");
    EXPECT_NE(third, nullptr);
    score_lcm_alive_deinitialize(third);
}

}  // namespace score::mw::lifecycle
