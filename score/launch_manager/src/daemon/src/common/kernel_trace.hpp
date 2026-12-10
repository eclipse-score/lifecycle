/********************************************************************************
 * Copyright (c) 2025 Contributors to the Eclipse Foundation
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
#endif

namespace score::mw::lifecycle::internal
{

/// @brief Inserts a labelled user event into the QNX kernel trace (a no-op elsewhere, and when no trace is running).
/// @details Used to mark milestones for performance analysis. Failures are ignored.
/// @see www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/t/traceevent.html
/// @see www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/t/trace_logf.html
inline void tracePoint(const char* label) noexcept
{
#if defined(__QNX__) && defined(ENABLE_QNX_KERNEL_TRACE_EVENTS)
    static_cast<void>(trace_logf(_NTO_TRACE_USERFIRST, label));
#else
    static_cast<void>(label);
#endif
}

}  // namespace score::mw::lifecycle::internal

#endif  // SCORE_LAUNCH_MANAGER_COMMON_KERNEL_TRACE_HPP
