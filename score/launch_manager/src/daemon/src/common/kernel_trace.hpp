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

namespace score::mw::lifecycle::internal
{

#if defined(__linux__) && defined(ENABLE_KERNEL_TRACE_EVENTS)
namespace detail
{

/// @brief Returns a file descriptor for the ftrace `trace_marker` file, or -1 if it is not available.
/// @details The file is opened once (thread-safe) and kept open for the lifetime of the process. The tracefs mount
/// point is either /sys/kernel/tracing or, on older setups, /sys/kernel/debug/tracing. Opening requires sufficient
/// privileges; if it fails, tracing is silently disabled.
inline int traceMarkerFd() noexcept
{
    static const int fd = []() noexcept {
        const int tracefs_fd = ::open("/sys/kernel/tracing/trace_marker", O_WRONLY | O_CLOEXEC);
        if (tracefs_fd >= 0)
        {
            return tracefs_fd;
        }
        return ::open("/sys/kernel/debug/tracing/trace_marker", O_WRONLY | O_CLOEXEC);
    }();
    return fd;
}

}  // namespace detail
#endif

/// @brief Inserts a labelled user event into the kernel trace (a no-op on other platforms, and when no trace is
/// running).
/// @details Used to mark milestones for performance analysis. Failures are ignored.
/// On Linux the label is written to the ftrace `trace_marker` file (see /sys/kernel/debug/tracing), and appears as a
/// `print` event in the trace.
/// @see https://docs.kernel.org/trace/ftrace.html#trace-marker
/// @see www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/t/traceevent.html
/// @see www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/t/trace_logf.html
inline void tracePoint(const char* label) noexcept
{
#if defined(__QNX__) && defined(ENABLE_KERNEL_TRACE_EVENTS)
    static_cast<void>(trace_logf(_NTO_TRACE_USERFIRST, "%s", label));
#elif defined(__linux__) && defined(ENABLE_KERNEL_TRACE_EVENTS)
    const int fd = detail::traceMarkerFd();
    if (fd >= 0)
    {
        // A single write() call produces a single trace event.
        static_cast<void>(::write(fd, label, std::strlen(label)));
    }
#else
    static_cast<void>(label);
#endif
}

}  // namespace score::mw::lifecycle::internal

#endif  // SCORE_LAUNCH_MANAGER_COMMON_KERNEL_TRACE_HPP
