// *******************************************************************************
// Copyright (c) 2026 Contributors to the Eclipse Foundation
//
// See the NOTICE file(s) distributed with this work for additional
// information regarding copyright ownership.
//
// This program and the accompanying materials are made available under the
// terms of the Apache License Version 2.0 which is available at
// <https://www.apache.org/licenses/LICENSE-2.0>
//
// SPDX-License-Identifier: Apache-2.0
// *******************************************************************************

//! Tags that name monitors, deadlines and states.

use crate::log;
use allocator::{BasicAllocator, HeapAllocator};
use containers::fixed_capacity::FixedCapacityStringIn;
use core::borrow::Borrow;
use core::fmt;
use core::hash::{Hash, Hasher};
use core::marker::PhantomData;

/// Defines the view, the owned tag and its heap alias of one tag kind.
macro_rules! tag_kind {
    (
        name: $name:literal,
        view: $view:ident, $view_doc:literal,
        basic: $basic:ident, $basic_doc:literal,
        alias: $alias:ident, $alias_doc:literal $(,)?
    ) => {
        #[doc = $view_doc]
        ///
        /// A view is a text pointer and a length with C layout, so the FFI passes it by value.
        /// Views compare by text, not by pointer.
        #[derive(Clone, Copy)]
        #[repr(C)]
        pub struct $view<'a> {
            data: *const u8,
            length: usize,
            _text: PhantomData<&'a str>,
        }

        impl<'a> $view<'a> {
            /// Creates a view of `text`.
            pub const fn new(text: &'a str) -> Self {
                Self {
                    data: text.as_ptr(),
                    length: text.len(),
                    _text: PhantomData,
                }
            }

            /// Returns the text.
            pub fn as_str(&self) -> &'a str {
                // SAFETY:
                // `data` and `length` come from a `&'a str` in `new`, so they describe valid UTF-8 that lives for `'a`.
                // The FFI creates views from C data under the same contract.
                unsafe { core::str::from_utf8_unchecked(core::slice::from_raw_parts(self.data, self.length)) }
            }
        }

        // SAFETY: a view is a shared `&'a str`, which is `Send`.
        unsafe impl Send for $view<'_> {}
        // SAFETY: a view is a shared `&'a str`, which is `Sync`.
        unsafe impl Sync for $view<'_> {}

        impl<'a> From<&'a str> for $view<'a> {
            fn from(text: &'a str) -> Self {
                Self::new(text)
            }
        }

        impl<'a, A: BasicAllocator> From<&'a $basic<A>> for $view<'a> {
            fn from(tag: &'a $basic<A>) -> Self {
                tag.view()
            }
        }

        impl PartialEq for $view<'_> {
            fn eq(&self, other: &Self) -> bool {
                self.as_str() == other.as_str()
            }
        }

        impl Eq for $view<'_> {}

        impl Hash for $view<'_> {
            fn hash<H: Hasher>(&self, state: &mut H) {
                self.as_str().hash(state);
            }
        }

        impl fmt::Debug for $view<'_> {
            fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
                write!(f, "{}({})", $name, self.as_str())
            }
        }

        impl log::ScoreDebug for $view<'_> {
            fn fmt(&self, f: log::Writer, _spec: &log::FormatSpec) -> Result<(), log::Error> {
                let name: &str = $name;
                log::score_write!(f, "{}({})", name, self.as_str())
            }
        }

        #[doc = $basic_doc]
        ///
        /// The tag owns a copy of its text, allocated by `A`.
        /// It is not `Clone`, because a copy allocates.
        /// To copy a tag, call `new_in(&tag, allocator)`.
        /// Tags compare by text, not by pointer.
        pub struct $basic<A: BasicAllocator = HeapAllocator>(FixedCapacityStringIn<A>);

        impl<A: BasicAllocator> $basic<A> {
            /// Creates a tag with a copy of `text`, allocated by `allocator`.
            ///
            /// # Panics
            ///
            /// Panics if the allocation fails.
            pub fn new_in<'a>(text: impl Into<$view<'a>>, allocator: A) -> Self {
                let text = text.into().as_str();
                let mut string = FixedCapacityStringIn::new(text.len(), allocator);
                string
                    .push_str(text)
                    .expect("Tag text fits the capacity allocated for it");
                Self(string)
            }

            /// Returns a view of the text of this tag.
            pub fn view(&self) -> $view<'_> {
                $view::new(self.as_str())
            }

            /// Returns the text.
            pub fn as_str(&self) -> &str {
                self.0.as_str()
            }
        }

        impl $basic<HeapAllocator> {
            /// Creates a tag with a copy of `text`, allocated on the heap.
            ///
            /// # Panics
            ///
            /// Panics if the allocation fails.
            pub fn new<'a>(text: impl Into<$view<'a>>) -> Self {
                Self::new_in(text, HeapAllocator)
            }
        }

        #[doc = $alias_doc]
        pub type $alias = $basic<HeapAllocator>;

        // SAFETY:
        // The tag gives out only shared access to its text through `&self`, and never mutates it after `new_in`.
        // The tag uses the allocator only in `new_in` and on drop, which have exclusive access.
        unsafe impl<A: BasicAllocator + Sync> Sync for $basic<A> {}

        impl<A: BasicAllocator, B: BasicAllocator> PartialEq<$basic<B>> for $basic<A> {
            fn eq(&self, other: &$basic<B>) -> bool {
                self.as_str() == other.as_str()
            }
        }

        impl<A: BasicAllocator> Eq for $basic<A> {}

        impl<A: BasicAllocator> PartialEq<$view<'_>> for $basic<A> {
            fn eq(&self, other: &$view<'_>) -> bool {
                self.as_str() == other.as_str()
            }
        }

        impl<A: BasicAllocator> PartialEq<$basic<A>> for $view<'_> {
            fn eq(&self, other: &$basic<A>) -> bool {
                self.as_str() == other.as_str()
            }
        }

        impl<A: BasicAllocator> Hash for $basic<A> {
            fn hash<H: Hasher>(&self, state: &mut H) {
                // Hashes as `str`, which `Borrow<str>` requires.
                self.as_str().hash(state);
            }
        }

        impl<A: BasicAllocator> Borrow<str> for $basic<A> {
            fn borrow(&self) -> &str {
                self.as_str()
            }
        }

        impl<A: BasicAllocator> fmt::Debug for $basic<A> {
            fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
                fmt::Debug::fmt(&self.view(), f)
            }
        }

        impl<A: BasicAllocator> log::ScoreDebug for $basic<A> {
            fn fmt(&self, f: log::Writer, spec: &log::FormatSpec) -> Result<(), log::Error> {
                log::ScoreDebug::fmt(&self.view(), f, spec)
            }
        }
    };
}

tag_kind! {
    name: "MonitorTag",
    view: MonitorTagView, "Names a monitor in the health monitor, referring to text it does not own.",
    basic: BasicMonitorTag, "Names a monitor, with its text allocated by `A`.",
    alias: MonitorTag, "Names a monitor, with its text allocated on the heap.",
}

tag_kind! {
    name: "DeadlineTag",
    view: DeadlineTagView, "Names a deadline in a deadline monitor, referring to text it does not own.",
    basic: BasicDeadlineTag, "Names a deadline, with its text allocated by `A`.",
    alias: DeadlineTag, "Names a deadline, with its text allocated on the heap.",
}

tag_kind! {
    name: "StateTag",
    view: StateTagView, "Names a state in a logic monitor, referring to text it does not own.",
    basic: BasicStateTag, "Names a state, with its text allocated by `A`.",
    alias: StateTag, "Names a state, with its text allocated on the heap.",
}

#[cfg(all(test, not(loom)))]
mod tests {
    use crate::log::score_write;
    use crate::tag::{
        BasicMonitorTag, DeadlineTag, DeadlineTagView, MonitorTag, MonitorTagView, StateTag, StateTagView,
    };
    use allocator::{AllocationError, BasicAllocator, HeapAllocator};
    use core::alloc::Layout;
    use core::fmt::Write;
    use core::hash::BuildHasher;
    use core::ptr::NonNull;
    use core::sync::atomic::{AtomicUsize, Ordering};
    use score_log::fmt::{Error, FormatSpec, Result as FmtResult, ScoreWrite};
    use std::collections::HashMap;
    use std::hash::RandomState;
    use std::sync::Arc;

    struct StringWriter {
        buffer: String,
    }

    impl StringWriter {
        pub fn new() -> Self {
            Self { buffer: String::new() }
        }

        pub fn get(&self) -> &str {
            self.buffer.as_str()
        }
    }

    impl ScoreWrite for StringWriter {
        fn write_bool(&mut self, v: &bool, _spec: &FormatSpec) -> FmtResult {
            write!(self.buffer, "{}", v).map_err(|_| Error)
        }

        fn write_f32(&mut self, v: &f32, _spec: &FormatSpec) -> FmtResult {
            write!(self.buffer, "{}", v).map_err(|_| Error)
        }

        fn write_f64(&mut self, v: &f64, _spec: &FormatSpec) -> FmtResult {
            write!(self.buffer, "{}", v).map_err(|_| Error)
        }

        fn write_i8(&mut self, v: &i8, _spec: &FormatSpec) -> FmtResult {
            write!(self.buffer, "{}", v).map_err(|_| Error)
        }

        fn write_i16(&mut self, v: &i16, _spec: &FormatSpec) -> FmtResult {
            write!(self.buffer, "{}", v).map_err(|_| Error)
        }

        fn write_i32(&mut self, v: &i32, _spec: &FormatSpec) -> FmtResult {
            write!(self.buffer, "{}", v).map_err(|_| Error)
        }

        fn write_i64(&mut self, v: &i64, _spec: &FormatSpec) -> FmtResult {
            write!(self.buffer, "{}", v).map_err(|_| Error)
        }

        fn write_u8(&mut self, v: &u8, _spec: &FormatSpec) -> FmtResult {
            write!(self.buffer, "{}", v).map_err(|_| Error)
        }

        fn write_u16(&mut self, v: &u16, _spec: &FormatSpec) -> FmtResult {
            write!(self.buffer, "{}", v).map_err(|_| Error)
        }

        fn write_u32(&mut self, v: &u32, _spec: &FormatSpec) -> FmtResult {
            write!(self.buffer, "{}", v).map_err(|_| Error)
        }

        fn write_u64(&mut self, v: &u64, _spec: &FormatSpec) -> FmtResult {
            write!(self.buffer, "{}", v).map_err(|_| Error)
        }

        fn write_str(&mut self, v: &str, _spec: &FormatSpec) -> FmtResult {
            write!(self.buffer, "{}", v).map_err(|_| Error)
        }
    }

    /// Allocator that counts its allocations and deallocations.
    #[derive(Clone, Default)]
    struct CountingAllocator {
        allocations: Arc<AtomicUsize>,
        deallocations: Arc<AtomicUsize>,
    }

    impl CountingAllocator {
        fn allocations(&self) -> usize {
            self.allocations.load(Ordering::Relaxed)
        }

        fn deallocations(&self) -> usize {
            self.deallocations.load(Ordering::Relaxed)
        }
    }

    impl BasicAllocator for CountingAllocator {
        fn allocate(&self, layout: Layout) -> Result<NonNull<u8>, AllocationError> {
            self.allocations.fetch_add(1, Ordering::Relaxed);
            HeapAllocator.allocate(layout)
        }

        unsafe fn deallocate(&self, ptr: NonNull<u8>, layout: Layout) {
            self.deallocations.fetch_add(1, Ordering::Relaxed);
            // SAFETY: the caller passes a pointer and layout of an earlier `allocate`, which used `HeapAllocator`.
            unsafe { HeapAllocator.deallocate(ptr, layout) }
        }
    }

    fn score_debug_string(value: &impl score_log::fmt::ScoreDebug) -> String {
        let mut writer = StringWriter::new();
        assert!(score_write!(&mut writer, "{:?}", value).is_ok());
        writer.get().to_string()
    }

    fn assert_send_sync<T: Send + Sync>() {}

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, comp_req__health_monitor__state_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that the text of a view points to the string that the view was made from.")]
    #[test]
    fn view_refers_to_its_text() {
        const TEXT: &str = "EXAMPLE";
        const VIEW: MonitorTagView<'static> = MonitorTagView::new(TEXT);
        assert_eq!(VIEW.as_str(), TEXT);
        assert_eq!(VIEW.as_str().as_ptr(), TEXT.as_ptr());
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, comp_req__health_monitor__state_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that two views of equal text at different addresses are equal.")]
    #[test]
    fn view_equality_compares_text_not_pointer() {
        let first = String::from("same");
        let second = String::from("same");
        assert_ne!(first.as_ptr(), second.as_ptr());
        assert_eq!(MonitorTagView::new(&first), MonitorTagView::new(&second));
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, comp_req__health_monitor__state_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that views with different text are unequal.")]
    #[test]
    fn view_different_text_is_unequal() {
        assert_ne!(MonitorTagView::new("first"), MonitorTagView::new("second"));
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, comp_req__health_monitor__state_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a view is unequal to a view whose text extends it by one character.")]
    #[test]
    fn view_prefix_is_unequal() {
        assert_ne!(MonitorTagView::new("tag"), MonitorTagView::new("tag1"));
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, comp_req__health_monitor__state_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a view of the first characters of a longer string has only those characters.")]
    #[test]
    fn view_of_part_of_buffer_has_only_that_text() {
        let buffer = "monitor_a,monitor_b";
        let view = MonitorTagView::new(&buffer[..9]);
        assert_eq!(view.as_str(), "monitor_a");
        assert_eq!(view, MonitorTagView::new("monitor_a"));
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, comp_req__health_monitor__state_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that a view converted from a string slice has the text of that slice.")]
    #[test]
    fn view_from_str() {
        let view: StateTagView = "state".into();
        assert_eq!(view.as_str(), "state");
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, comp_req__health_monitor__state_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that a tag copies its text, so changing the source string after construction leaves the tag unchanged.")]
    #[test]
    fn owned_tag_keeps_its_text_when_the_source_changes() {
        let mut source = String::from("before");
        let tag = MonitorTag::new(source.as_str());
        source.replace_range(.., "after!");
        assert_eq!(tag.as_str(), "before");
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, comp_req__health_monitor__state_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that tags are equal when their texts are equal, and unequal for a different text and for a longer text.")]
    #[test]
    fn owned_tag_equality_compares_text() {
        assert_eq!(MonitorTag::new("same"), MonitorTag::new("same"));
        assert_ne!(MonitorTag::new("first"), MonitorTag::new("second"));
        assert_ne!(MonitorTag::new("tag"), MonitorTag::new("tag1"));
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, comp_req__health_monitor__state_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that a tag and a view of the same kind compare equal in both orders when their texts are equal.")]
    #[test]
    fn owned_tag_compares_by_text_with_views() {
        let tag = DeadlineTag::new("deadline");
        assert_eq!(tag, DeadlineTagView::new("deadline"));
        assert_eq!(DeadlineTagView::new("deadline"), tag);
        assert_ne!(tag, DeadlineTagView::new("other"));
        assert_eq!(tag.view(), DeadlineTagView::new("deadline"));
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, comp_req__health_monitor__state_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that a tag with a custom allocator compares by text with a tag that uses the heap allocator.")]
    #[test]
    fn owned_tag_compares_across_allocators() {
        let allocator = CountingAllocator::default();
        let counted = BasicMonitorTag::new_in("monitor", allocator);
        assert_eq!(counted, MonitorTag::new("monitor"));
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("TestType", "interface-test")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that the view of a tag refers to the text of the tag without copying it.")]
    #[test]
    fn view_of_owned_tag_refers_to_its_text() {
        let tag = StateTag::new("state");
        let view = tag.view();
        assert_eq!(view.as_str().as_ptr(), tag.as_str().as_ptr());
        let from_ref = StateTagView::from(&tag);
        assert_eq!(from_ref.as_str().as_ptr(), tag.as_str().as_ptr());
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, comp_req__health_monitor__state_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that a tag made from another tag is equal to it and holds its own copy of the text.")]
    #[test]
    fn owned_tag_from_another_owned_tag_copies_the_text() {
        let first = MonitorTag::new("monitor");
        let second = MonitorTag::new(&first);
        assert_eq!(first, second);
        assert_ne!(first.as_str().as_ptr(), second.as_str().as_ptr());
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, comp_req__health_monitor__state_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "boundary-values")]
    // #[record_property("Description", "Check that a tag with empty text equals an empty view and allocates nothing.")]
    #[test]
    fn owned_tag_with_empty_text() {
        let allocator = CountingAllocator::default();
        let tag = BasicMonitorTag::new_in("", allocator.clone());
        assert_eq!(tag.as_str(), "");
        assert_eq!(tag, MonitorTagView::new(""));
        assert_eq!(allocator.allocations(), 0);
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, comp_req__health_monitor__state_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that a tag allocates its text through its allocator, does not allocate when moved and frees the text when dropped.")]
    #[test]
    fn owned_tag_uses_its_allocator() {
        let allocator = CountingAllocator::default();
        let tag = BasicMonitorTag::new_in("monitor", allocator.clone());
        assert_eq!(allocator.allocations(), 1);
        assert_eq!(allocator.deallocations(), 0);

        // A move does not allocate.
        let moved = tag;
        assert_eq!(moved.as_str(), "monitor");
        assert_eq!(allocator.allocations(), 1);

        drop(moved);
        assert_eq!(allocator.deallocations(), 1);
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, comp_req__health_monitor__state_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that a tag, its view and its text have the same hash.")]
    #[test]
    fn owned_tag_view_and_str_hash_alike() {
        let state = RandomState::new();
        let tag = MonitorTag::new("monitor");
        assert_eq!(state.hash_one(&tag), state.hash_one("monitor"));
        assert_eq!(state.hash_one(tag.view()), state.hash_one("monitor"));
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__monitor_id, comp_req__health_monitor__deadline_id, comp_req__health_monitor__state_id")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that a map keyed by tags finds an entry by the text of its tag and finds no entry for another text.")]
    #[test]
    fn owned_tag_map_is_found_by_str() {
        let mut map = HashMap::new();
        map.insert(MonitorTag::new("monitor"), 1);
        let view = MonitorTagView::new("monitor");
        assert_eq!(map.get(view.as_str()), Some(&1));
        assert_eq!(map.get("other"), None);
    }

    #[test]
    fn tags_are_send_and_sync() {
        assert_send_sync::<MonitorTagView>();
        assert_send_sync::<DeadlineTagView>();
        assert_send_sync::<StateTagView>();
        assert_send_sync::<MonitorTag>();
        assert_send_sync::<DeadlineTag>();
        assert_send_sync::<StateTag>();
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__failure_log")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that the debug format of a monitor tag and of its view shows the text.")]
    #[test]
    fn monitor_tag_debug() {
        let tag = MonitorTag::new("EXAMPLE");
        assert_eq!(format!("{:?}", tag), "MonitorTag(EXAMPLE)");
        assert_eq!(format!("{:?}", tag.view()), "MonitorTag(EXAMPLE)");
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__failure_log")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that the score debug format of a monitor tag and of its view shows the text.")]
    #[test]
    fn monitor_tag_score_debug() {
        let tag = MonitorTag::new("EXAMPLE");
        assert_eq!(score_debug_string(&tag), "MonitorTag(EXAMPLE)");
        assert_eq!(score_debug_string(&tag.view()), "MonitorTag(EXAMPLE)");
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__failure_log")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that the debug format of a deadline tag and of its view shows the text.")]
    #[test]
    fn deadline_tag_debug() {
        let tag = DeadlineTag::new("EXAMPLE");
        assert_eq!(format!("{:?}", tag), "DeadlineTag(EXAMPLE)");
        assert_eq!(format!("{:?}", tag.view()), "DeadlineTag(EXAMPLE)");
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__failure_log")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that the score debug format of a deadline tag and of its view shows the text.")]
    #[test]
    fn deadline_tag_score_debug() {
        let tag = DeadlineTag::new("EXAMPLE");
        assert_eq!(score_debug_string(&tag), "DeadlineTag(EXAMPLE)");
        assert_eq!(score_debug_string(&tag.view()), "DeadlineTag(EXAMPLE)");
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__failure_log")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that the debug format of a state tag and of its view shows the text.")]
    #[test]
    fn state_tag_debug() {
        let tag = StateTag::new("EXAMPLE");
        assert_eq!(format!("{:?}", tag), "StateTag(EXAMPLE)");
        assert_eq!(format!("{:?}", tag.view()), "StateTag(EXAMPLE)");
    }

    // TODO(#1356): enable once test_properties is available.
    // #[record_property("PartiallyVerifies", "comp_req__health_monitor__failure_log")]
    // #[record_property("TestType", "requirements-based")]
    // #[record_property("DerivationTechnique", "design-analysis")]
    // #[record_property("Description", "Check that the score debug format of a state tag and of its view shows the text.")]
    #[test]
    fn state_tag_score_debug() {
        let tag = StateTag::new("EXAMPLE");
        assert_eq!(score_debug_string(&tag), "StateTag(EXAMPLE)");
        assert_eq!(score_debug_string(&tag.view()), "StateTag(EXAMPLE)");
    }
}
