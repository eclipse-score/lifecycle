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

#include "score/health_monitor/tag.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

using namespace score::health_monitor;

namespace
{

constexpr MonitorTagView kConstexprTag{"abc"};

/// @brief Text longer than the small-string buffer of every standard library, so a copy allocates.
constexpr std::string_view kLongText{"a monitor tag longer than any small-string buffer"};

/// @brief Allocator that counts its allocations.
template <typename T>
class CountingAllocator
{
  public:
    using value_type = T;
    using propagate_on_container_move_assignment = std::true_type;

    explicit CountingAllocator(std::size_t& allocations) noexcept : allocations_{&allocations}
    {
    }

    template <typename U>
    // NOLINTNEXTLINE(google-explicit-constructor): rebinding conversion that allocator_traits requires.
    CountingAllocator(const CountingAllocator<U>& other) noexcept : allocations_{other.Allocations()}
    {
    }

    T* allocate(const std::size_t count)
    {
        ++(*allocations_);
        return std::allocator<T>{}.allocate(count);
    }

    void deallocate(T* const pointer, const std::size_t count) noexcept
    {
        std::allocator<T>{}.deallocate(pointer, count);
    }

    std::size_t* Allocations() const noexcept
    {
        return allocations_;
    }

    friend bool operator==(const CountingAllocator& lhs, const CountingAllocator& rhs) noexcept
    {
        return lhs.allocations_ == rhs.allocations_;
    }

    friend bool operator!=(const CountingAllocator& lhs, const CountingAllocator& rhs) noexcept
    {
        return !(lhs == rhs);
    }

  private:
    std::size_t* allocations_;
};

using CountingMonitorTag = BasicMonitorTag<CountingAllocator<char>>;

/// @brief True if a call to `View()` on a `T` compiles.
template <typename T, typename = void>
struct HasView : std::false_type
{
};

template <typename T>
struct HasView<T, std::void_t<decltype(std::declval<T>().View())>> : std::true_type
{
};

}  // namespace

static_assert(kConstexprTag.Size() == 3U);
static_assert(kConstexprTag == MonitorTagView{"abc"});
static_assert(kConstexprTag != MonitorTagView{"abd"});

static_assert(!std::is_same_v<MonitorTagView, DeadlineTagView>);
static_assert(!std::is_same_v<MonitorTagView, StateTagView>);
static_assert(!std::is_same_v<DeadlineTagView, StateTagView>);
static_assert(!std::is_convertible_v<MonitorTagView, DeadlineTagView>);
static_assert(!std::is_convertible_v<DeadlineTagView, StateTagView>);
static_assert(!std::is_convertible_v<StateTagView, MonitorTagView>);
static_assert(!std::is_convertible_v<std::string_view, MonitorTagView>);

static_assert(!std::is_copy_constructible_v<MonitorTag>);
static_assert(!std::is_copy_assignable_v<MonitorTag>);
static_assert(std::is_nothrow_move_constructible_v<MonitorTag>);
static_assert(std::is_nothrow_move_assignable_v<MonitorTag>);
static_assert(!std::is_copy_constructible_v<CountingMonitorTag>);
static_assert(std::is_nothrow_move_constructible_v<CountingMonitorTag>);
static_assert(std::is_nothrow_move_assignable_v<CountingMonitorTag>);
static_assert(std::is_convertible_v<const MonitorTag&, MonitorTagView>);
static_assert(std::is_convertible_v<const CountingMonitorTag&, MonitorTagView>);
static_assert(std::is_convertible_v<const DeadlineTag&, DeadlineTagView>);
static_assert(std::is_convertible_v<const StateTag&, StateTagView>);
static_assert(!std::is_convertible_v<const MonitorTag&, DeadlineTagView>);
static_assert(!std::is_convertible_v<const StateTag&, MonitorTagView>);
static_assert(!std::is_convertible_v<MonitorTagView, MonitorTag>);
static_assert(!std::is_convertible_v<std::string_view, MonitorTag>);
static_assert(std::is_constructible_v<MonitorTag, MonitorTagView>);
static_assert(std::is_constructible_v<MonitorTag, std::string_view>);
static_assert(!std::is_constructible_v<MonitorTag, DeadlineTagView>);

// A view of a temporary tag would dangle at the end of the full expression.
static_assert(!std::is_constructible_v<MonitorTagView, MonitorTag&&>);
static_assert(!std::is_convertible_v<MonitorTag&&, MonitorTagView>);
static_assert(!std::is_constructible_v<MonitorTagView, CountingMonitorTag&&>);
static_assert(!std::is_convertible_v<CountingMonitorTag&&, MonitorTagView>);
static_assert(HasView<const MonitorTag&>::value);
static_assert(!HasView<MonitorTag>::value);

TEST(TagTest, EqualityComparesTextNotPointer)
{
    RecordProperty(
        "PartiallyVerifies",
        "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, "
        "comp_req__health_monitor__state_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty("Description", "Check that two tags with equal text at different addresses are equal.");

    const char first[]{"same"};
    const char second[]{"same"};
    ASSERT_NE(static_cast<const void*>(first), static_cast<const void*>(second));

    EXPECT_TRUE(MonitorTagView{first} == MonitorTagView{second});
    EXPECT_FALSE(MonitorTagView{first} != MonitorTagView{second});
}

TEST(TagTest, DifferentTextIsUnequal)
{
    RecordProperty(
        "PartiallyVerifies",
        "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, "
        "comp_req__health_monitor__state_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty("Description", "Check that tags with different text are unequal.");

    EXPECT_TRUE(MonitorTagView{"one"} != MonitorTagView{"two"});
    EXPECT_FALSE(MonitorTagView{"one"} == MonitorTagView{"two"});
}

TEST(TagTest, PrefixIsUnequal)
{
    RecordProperty(
        "PartiallyVerifies",
        "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, "
        "comp_req__health_monitor__state_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that a tag is unequal to a tag whose text extends it by one character.");

    EXPECT_TRUE(MonitorTagView{"abc"} != MonitorTagView{"abcd"});
}

TEST(TagTest, SizeExcludesTerminatingNull)
{
    RecordProperty(
        "PartiallyVerifies",
        "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, "
        "comp_req__health_monitor__state_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Check that the size of a view of a string literal counts its characters without the terminating null.");

    const MonitorTagView tag{"hello"};

    EXPECT_EQ(tag.Size(), 5U);
}

TEST(TagTest, EmptyTextHasSizeZero)
{
    RecordProperty(
        "PartiallyVerifies",
        "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, "
        "comp_req__health_monitor__state_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty("Description", "Check that a tag with empty text has size zero and equals another empty tag.");

    const MonitorTagView tag{""};

    EXPECT_EQ(tag.Size(), 0U);
    EXPECT_TRUE(tag == MonitorTagView{""});
}

TEST(TagTest, DataPointsToText)
{
    RecordProperty(
        "PartiallyVerifies",
        "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, "
        "comp_req__health_monitor__state_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty("Description", "Check that the data of a view points to the text that the view refers to.");

    const std::string text{"deadline"};
    const DeadlineTagView tag{text};

    EXPECT_EQ(tag.Data(), text.data());
    EXPECT_EQ(tag.Size(), text.size());
}

TEST(TagTest, ViewOfPartOfBufferHasOnlyThatText)
{
    RecordProperty(
        "PartiallyVerifies",
        "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, "
        "comp_req__health_monitor__state_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty(
        "Description",
        "Check that a view of the first characters of a longer buffer, which is not null-terminated there, has only "
        "those characters.");

    const std::string buffer{"abcdef"};
    const StateTagView tag{std::string_view{buffer}.substr(0U, 3U)};

    EXPECT_EQ(tag.Size(), 3U);
    EXPECT_TRUE(tag == StateTagView{"abc"});
    EXPECT_TRUE(tag != StateTagView{"abcdef"});
}

TEST(TagTest, OwnedTagKeepsItsTextWhenTheSourceChanges)
{
    RecordProperty(
        "PartiallyVerifies",
        "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, "
        "comp_req__health_monitor__state_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Check that a tag copies its text, so overwriting the source buffer after construction leaves the tag "
        "unchanged.");

    std::string buffer{"planner"};
    const MonitorTag tag{buffer};
    buffer.assign(buffer.size(), 'x');

    EXPECT_TRUE(tag == MonitorTagView{"planner"});
    EXPECT_NE(static_cast<const void*>(tag.Data()), static_cast<const void*>(buffer.data()));
}

TEST(TagTest, OwnedTagOfPartOfBufferIsNullTerminated)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "boundary-values");
    RecordProperty(
        "Description",
        "Check that a tag copied from a view that is not null-terminated has only the viewed characters and a "
        "terminating null.");

    const std::string buffer{"abcdef"};
    const StateTag tag{StateTagView{std::string_view{buffer}.substr(0U, 3U)}};

    EXPECT_EQ(tag.Size(), 3U);
    EXPECT_STREQ(tag.Data(), "abc");
}

TEST(TagTest, OwnedTagComparesByTextWithTagsAndViews)
{
    RecordProperty(
        "PartiallyVerifies",
        "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, "
        "comp_req__health_monitor__state_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Check that tags and views of the same kind compare equal when their texts are equal, in every combination.");

    const MonitorTag first{"same"};
    const MonitorTag second{"same"};
    const MonitorTag other{"other"};

    EXPECT_TRUE(first == second);
    EXPECT_FALSE(first != second);
    EXPECT_TRUE(first != other);
    EXPECT_TRUE(first == MonitorTagView{"same"});
    EXPECT_TRUE(MonitorTagView{"same"} == first);
    EXPECT_TRUE(first != MonitorTagView{"other"});
    EXPECT_TRUE(MonitorTagView{"other"} != first);
}

TEST(TagTest, ViewOfOwnedTagRefersToItsText)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty("Description", "Check that the view of a tag refers to the text of the tag without copying it.");

    const DeadlineTag tag{"deadline"};
    const DeadlineTagView implicit_view{tag};
    const DeadlineTagView explicit_view{tag.View()};

    EXPECT_EQ(implicit_view.Data(), tag.Data());
    EXPECT_EQ(explicit_view.Data(), tag.Data());
    EXPECT_EQ(implicit_view.Size(), tag.Size());
}

TEST(TagTest, OwnedTagUsesItsAllocator)
{
    RecordProperty(
        "PartiallyVerifies",
        "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, "
        "comp_req__health_monitor__state_id");
    RecordProperty("TestType", "requirements-based");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Check that a tag with a custom allocator allocates its text through that allocator and compares by text "
        "with a tag that uses the default allocator.");

    std::size_t allocations{0U};
    const CountingMonitorTag tag{kLongText, CountingAllocator<char>{allocations}};

    EXPECT_GE(allocations, 1U);
    const MonitorTag default_tag{kLongText};
    EXPECT_TRUE(tag == MonitorTagView{default_tag});
    EXPECT_TRUE(default_tag == MonitorTagView{tag});
}

TEST(TagTest, MovingAnOwnedTagDoesNotAllocate)
{
    RecordProperty("TestType", "interface-test");
    RecordProperty("DerivationTechnique", "design-analysis");
    RecordProperty(
        "Description",
        "Check that moving a tag, by construction and by assignment, hands its text over without an allocation.");

    std::size_t allocations{0U};
    CountingMonitorTag source{kLongText, CountingAllocator<char>{allocations}};
    CountingMonitorTag target{MonitorTagView{"short"}, CountingAllocator<char>{allocations}};
    const std::size_t after_construction{allocations};

    CountingMonitorTag moved{std::move(source)};
    target = std::move(moved);

    EXPECT_EQ(allocations, after_construction);
    EXPECT_TRUE(target == MonitorTagView{kLongText});
}
