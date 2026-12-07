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

#ifndef SCORE_HEALTH_MONITOR_TAG_H
#define SCORE_HEALTH_MONITOR_TAG_H

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>

namespace score::health_monitor
{
namespace details
{

template <typename Kind, typename Allocator>
class Tag;

/// @brief Name of a monitor, deadline or state that refers to text it does not own, compared by text.
/// @tparam Kind Empty type that makes each tag kind a distinct type.
/// @warning The text must outlive the view.
template <typename Kind>
class TagView final
{
  public:
    /// @brief Creates a view of `text`, e.g. a string literal, a `std::string` or a buffer read from a file.
    constexpr explicit TagView(const std::string_view text) noexcept : text_{text}
    {
    }

    /// @brief Creates a view of the text of `tag`, whatever allocator the tag uses.
    /// @note Implicit, so a tag that is not a temporary passes where a view is taken.
    template <typename Allocator>
    // NOLINTNEXTLINE(google-explicit-constructor): implicit by design, see above.
    TagView(const Tag<Kind, Allocator>& tag) noexcept : text_{tag.Data(), tag.Size()}
    {
    }

    /// @brief Rejects a temporary tag, because a view of it would dangle at the end of the full expression.
    template <typename Allocator>
    TagView(const Tag<Kind, Allocator>&& tag) = delete;

    /// @brief Returns the text, which is not null-terminated in general.
    constexpr const char* Data() const noexcept
    {
        return text_.data();
    }

    /// @brief Returns the length of the text.
    constexpr std::size_t Size() const noexcept
    {
        return text_.size();
    }

    /// @brief Compares the text, not the pointer.
    friend constexpr bool operator==(const TagView lhs, const TagView rhs) noexcept
    {
        return lhs.text_ == rhs.text_;
    }

    /// @brief Returns true if the texts differ.
    friend constexpr bool operator!=(const TagView lhs, const TagView rhs) noexcept
    {
        return !(lhs == rhs);
    }

  private:
    std::string_view text_;
};

/// @brief Name of a monitor, deadline or state that owns its text, compared by text.
/// @tparam Kind Empty type that makes each tag kind a distinct type.
/// @tparam Allocator Allocator of `char` for the text.
/// It must propagate on move assignment or always compare equal, so a move never allocates.
/// @note A tag is movable but not copyable, because a copy allocates.
/// Copy it explicitly with `Tag{other.View()}`.
template <typename Kind, typename Allocator = std::allocator<char>>
class Tag final
{
  public:
    using allocator_type = Allocator;

    static_assert(
        std::allocator_traits<Allocator>::propagate_on_container_move_assignment::value ||
            std::allocator_traits<Allocator>::is_always_equal::value,
        "A tag allocator must propagate on move assignment or always compare equal.");
    static_assert(
        std::is_same_v<typename std::allocator_traits<Allocator>::value_type, char>,
        "A tag allocator must allocate char.");

    /// @brief Creates a tag with a copy of the text that `text` refers to.
    /// @note An allocation failure terminates the process.
    explicit Tag(const TagView<Kind> text, const Allocator& allocator = Allocator{}) noexcept
        : text_{text.Data(), text.Size(), allocator}
    {
    }

    /// @brief Creates a tag with a copy of `text`, e.g. a string literal or text read from a file.
    /// @note An allocation failure terminates the process.
    explicit Tag(const std::string_view text, const Allocator& allocator = Allocator{}) noexcept
        : Tag{TagView<Kind>{text}, allocator}
    {
    }

    Tag(const Tag&) = delete;
    Tag(Tag&&) noexcept = default;
    ~Tag() = default;
    Tag& operator=(const Tag&) & = delete;
    Tag& operator=(Tag&&) & noexcept = default;

    /// @brief Returns a view of the text of this tag.
    TagView<Kind> View() const& noexcept
    {
        return TagView<Kind>{*this};
    }

    /// @brief Rejects a temporary tag, because a view of it would dangle at the end of the full expression.
    TagView<Kind> View() const&& = delete;

    /// @brief Returns the text, which ends with a null character that `Size()` does not count.
    const char* Data() const noexcept
    {
        return text_.data();
    }

    /// @brief Returns the length of the text without the terminating null character.
    std::size_t Size() const noexcept
    {
        return text_.size();
    }

    /// @brief Compares the text, not the pointer.
    friend bool operator==(const Tag& lhs, const Tag& rhs) noexcept
    {
        return lhs.View() == rhs.View();
    }

    /// @brief Returns true if the texts differ.
    friend bool operator!=(const Tag& lhs, const Tag& rhs) noexcept
    {
        return !(lhs == rhs);
    }

  private:
    std::basic_string<char, std::char_traits<char>, Allocator> text_;
};

/// @brief Kind of `MonitorTagView` and `BasicMonitorTag`.
struct MonitorTagKind
{
};
/// @brief Kind of `DeadlineTagView` and `BasicDeadlineTag`.
struct DeadlineTagKind
{
};
/// @brief Kind of `StateTagView` and `BasicStateTag`.
struct StateTagKind
{
};

}  // namespace details

/// @brief Names a monitor in the health monitor.
using MonitorTagView = details::TagView<details::MonitorTagKind>;
/// @brief Names a deadline in a deadline monitor.
using DeadlineTagView = details::TagView<details::DeadlineTagKind>;
/// @brief Names a state in a logic monitor.
using StateTagView = details::TagView<details::StateTagKind>;

/// @brief Names a monitor, with its text allocated by `Allocator`.
template <typename Allocator>
using BasicMonitorTag = details::Tag<details::MonitorTagKind, Allocator>;
/// @brief Names a deadline, with its text allocated by `Allocator`.
template <typename Allocator>
using BasicDeadlineTag = details::Tag<details::DeadlineTagKind, Allocator>;
/// @brief Names a state, with its text allocated by `Allocator`.
template <typename Allocator>
using BasicStateTag = details::Tag<details::StateTagKind, Allocator>;

/// @brief Names a monitor, with its text allocated by `std::allocator`.
using MonitorTag = BasicMonitorTag<std::allocator<char>>;
/// @brief Names a deadline, with its text allocated by `std::allocator`.
using DeadlineTag = BasicDeadlineTag<std::allocator<char>>;
/// @brief Names a state, with its text allocated by `std::allocator`.
using StateTag = BasicStateTag<std::allocator<char>>;

static_assert(
    std::is_standard_layout_v<MonitorTagView> && std::is_trivially_copyable_v<MonitorTagView>,
    "A C interface passes tag views by value.");
static_assert(
    std::is_standard_layout_v<DeadlineTagView> && std::is_trivially_copyable_v<DeadlineTagView>,
    "A C interface passes tag views by value.");
static_assert(
    std::is_standard_layout_v<StateTagView> && std::is_trivially_copyable_v<StateTagView>,
    "A C interface passes tag views by value.");
static_assert(
    !std::is_copy_constructible_v<MonitorTag> && std::is_nothrow_move_constructible_v<MonitorTag>,
    "A tag copy allocates, so it is never implicit.");

}  // namespace score::health_monitor

#endif  // SCORE_HEALTH_MONITOR_TAG_H
