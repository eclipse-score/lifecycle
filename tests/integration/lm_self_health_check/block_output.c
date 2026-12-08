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

// Hangs the control loop of the Launch Manager, loaded with LD_PRELOAD.
// While the file in BLOCK_OUTPUT_FILE exists, write() to stdout or stderr blocks the main thread, which runs the loop.
// Other threads that log stall too, because mw::log writes its output under one mutex.
// The blocked thread appends each event to the file in BLOCK_OUTPUT_LOG as `<monotonic ms> <event>`:
//
//   output_blocked fd=<fd>
//   output_still_blocked   every 100 ms
//   output_released

// RTLD_NEXT and clock_gettime() need the platform extensions.
// The QNX toolchain may already define _QNX_SOURCE.
#ifndef __QNXNTO__
#define _GNU_SOURCE
#elif !defined(_QNX_SOURCE)
#define _QNX_SOURCE
#endif
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef ssize_t (*write_function)(int, const void*, size_t);

static pthread_t g_main_thread;

static write_function real_write(void)
{
    static write_function function = NULL;
    if (function == NULL)
    {
        void* address = dlsym(RTLD_NEXT, "write");
        // memcpy(), because ISO C does not define casting an object pointer to a function pointer.
        memcpy(&function, &address, sizeof(function));
    }
    return function;
}

// Runs in the main thread before main().
static void initialize(void) __attribute__((constructor));

static void initialize(void)
{
    g_main_thread = pthread_self();
    (void)real_write();
}

static void log_event(const char* format, ...) __attribute__((format(printf, 1, 2)));

static void log_event(const char* format, ...)
{
    // Only the main thread logs, so the log needs no lock.
    static int log_fd = -1;
    if (log_fd < 0)
    {
        const char* path = getenv("BLOCK_OUTPUT_LOG");
        if (path == NULL)
        {
            return;
        }
        log_fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
        if (log_fd < 0)
        {
            return;
        }
    }
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    char line[80];
    int length = snprintf(line, sizeof(line), "%lld ", (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000);
    va_list args;
    va_start(args, format);
    length += vsnprintf(line + length, sizeof(line) - (size_t)length - 1U, format, args);
    va_end(args);
    if (length > (int)sizeof(line) - 2)
    {
        length = (int)sizeof(line) - 2;
    }
    line[length++] = '\n';
    (void)real_write()(log_fd, line, (size_t)length);
}

static int is_output_blocked(void)
{
    const char* path = getenv("BLOCK_OUTPUT_FILE");
    return (path != NULL) && (access(path, F_OK) == 0);
}

ssize_t write(int fd, const void* buffer, size_t count)
{
    if (((fd == STDOUT_FILENO) || (fd == STDERR_FILENO)) && pthread_equal(pthread_self(), g_main_thread) &&
        is_output_blocked())
    {
        log_event("output_blocked fd=%d", fd);
        const struct timespec poll_interval = {0, 100L * 1000000L};
        while (is_output_blocked())
        {
            (void)nanosleep(&poll_interval, NULL);
            log_event("output_still_blocked");
        }
        log_event("output_released");
    }
    return real_write()(fd, buffer, count);
}
