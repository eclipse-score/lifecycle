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
#ifndef SCORE_LAUNCH_MANAGER_COMMON_KERNEL_TRACE_HPP
#define SCORE_LAUNCH_MANAGER_COMMON_KERNEL_TRACE_HPP

#if defined(__QNX__)
#include <sys/neutrino.h>
#include <sys/trace.h>
#elif defined(__linux__)
#include <fcntl.h>
#include <unistd.h>

#include <cstring>
#endif

#include <cstddef>

namespace score::mw::lifecycle::internal
{

#if defined(__linux__) && defined(ENABLE_KERNEL_TRACE_EVENTS)
namespace detail
{

/// @brief Returns a file descriptor for the ftrace `trace_marker` file, or -1 if it is not available.
/// @details The file is opened once (thread-safe) and kept open for the lifetime of the process.
/// @details If we fail to open the trace_marker file, tracing is silently disabled.
/// @note The tracefs mount point is /sys/kernel/tracing (since Linux 4.1). We don't support the older
/// /sys/kernel/debug/tracing/ mount.
inline int traceMarkerFd() noexcept
{
    static const int fd = ::open("/sys/kernel/tracing/trace_marker", O_WRONLY | O_CLOEXEC);
    return fd;
}

}  // namespace detail
#endif

/// @brief Inserts a labelled user event into the kernel trace (a no-op on other platforms, and when no trace is
/// running).
/// @details Used to mark milestones for performance analysis. Failures are ignored.
/// On Linux the label is written to the ftrace `trace_marker` file (see /sys/kernel/tracing), and appears as a
/// `print` event in the trace.
/// @see https://docs.kernel.org/trace/ftrace.html#trace-marker
/// @see www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/t/traceevent.html
/// @see www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/t/trace_logf.html
/// @tparam N Size of the string literal, including the terminating NUL.
/// @note The label must be a string literal, and its length must not be a multiple of 8 characters. On QNX the text of
/// such a user event has no terminating NUL in the trace, so `traceprinter` cannot decode it (the label is then only
/// available as raw data words). This is checked at compile time, on all platforms.
template <std::size_t N>
inline void tracePoint(const char (&label)[N]) noexcept
{
    static_assert(
        (N - 1U) % 8U != 0U,
        "tracePoint(): the label length must not be a multiple of 8 characters, QNX cannot decode it");
#if defined(__QNX__) && defined(ENABLE_KERNEL_TRACE_EVENTS)
    static_cast<void>(trace_logf(_NTO_TRACE_USERFIRST, "%s", label));
#elif defined(__linux__) && defined(ENABLE_KERNEL_TRACE_EVENTS)
    const int fd = detail::traceMarkerFd();
    if (fd >= 0)
    {
        // A single write() call produces a single trace event.
        static_cast<void>(::write(fd, label, N - 1));
    }
#else
    static_cast<void>(label);
#endif
}

}  // namespace score::mw::lifecycle::internal

#endif  // SCORE_LAUNCH_MANAGER_COMMON_KERNEL_TRACE_HPP
