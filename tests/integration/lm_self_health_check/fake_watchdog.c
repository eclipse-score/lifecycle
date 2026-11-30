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

/// @file  fake_watchdog.c
/// @brief Test-only watchdog device for the Launch Manager, loaded with LD_PRELOAD.
///
/// The library intercepts open(), ioctl(), write() and close(). open() of the path
/// in FAKE_WATCHDOG_DEVICE returns a descriptor of /dev/null, and the watchdog
/// ioctl() requests on that descriptor are emulated. Every call on the device is
/// appended to the file in FAKE_WATCHDOG_LOG as `<monotonic ms> <event>`:
///
///   open pid=<pid>            the device was opened by process <pid>
///   gettimeout_ms <ms>        WDIOC_GETTIMEOUT
///   gettimeleft_ms <ms>       WDIOC_GETTIMELEFT
///   settimeout_ms <ms>        WDIOC_SETTIMEOUT
///   setoptions <hex>          WDIOC_SETOPTIONS (0x2 enable, 0x1 disable)
///   keepalive                 WDIOC_KEEPALIVE
///   write <n>                 write() of n bytes (magic close)
///   close                     close()
///
/// Timeouts are logged in milliseconds on both platforms; Linux passes seconds.
/// All other calls are passed to the next definition of the symbol (libc).

// RTLD_NEXT, clock_gettime() and getpid() need the platform extensions.
#ifdef __QNXNTO__
#define _QNX_SOURCE
#else
#define _GNU_SOURCE
#endif
#include <dlfcn.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <errno.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef __QNXNTO__
// Same definitions as score/launch_manager/src/daemon/src/watchdog/details/Watchdog.hpp.
#define WATCHDOG_IOCTL_BASE 'W'
#define WDIOC_SETOPTIONS    _IOW(WATCHDOG_IOCTL_BASE, 4, int32_t)
#define WDIOC_KEEPALIVE     _IOR(WATCHDOG_IOCTL_BASE, 5, int32_t)
#define WDIOC_SETTIMEOUT    _IOWR(WATCHDOG_IOCTL_BASE, 6, int32_t)
#define WDIOC_GETTIMEOUT    _IOR(WATCHDOG_IOCTL_BASE, 7, int32_t)
#define WDIOC_GETTIMELEFT   _IOR(WATCHDOG_IOCTL_BASE, 10, int32_t)
// QNX passes timeouts in milliseconds.
#define TIMEOUT_UNIT_MS 1
typedef int ioctl_request_t;
#else
#include <linux/watchdog.h>
// Linux passes timeouts in seconds.
#define TIMEOUT_UNIT_MS 1000
typedef unsigned long ioctl_request_t;
#endif

// Timeout reported before the Launch Manager sets its own, different from any tested value.
#define INITIAL_TIMEOUT_MS 60000

typedef int (*open_fn)(const char*, int, ...);
typedef int (*ioctl_fn)(int, ioctl_request_t, ...);
typedef ssize_t (*write_fn)(int, const void*, size_t);
typedef int (*close_fn)(int);

// Taken only for calls on the device. Calls on any other descriptor never touch it, so
// they are not serialized and stay safe in signal handlers and after fork().
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
// Descriptor of the fake device, or -1. Read without the lock to recognize device calls.
static atomic_int g_device_fd = -1;
static int g_log_fd = -1;
static int32_t g_timeout_ms = INITIAL_TIMEOUT_MS;
static int64_t g_last_keepalive_ms = 0;

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

// Returns the next definition of `name` after this library, i.e. the one of libc.
// memcpy converts the object pointer of dlsym() to a function pointer, a conversion
// that ISO C does not define for a cast.
static void next_symbol(const char* name, void* function_pointer, size_t size)
{
    void* address = dlsym(RTLD_NEXT, name);
    memcpy(function_pointer, &address, size);
}

static open_fn real_open(void)
{
    static open_fn fn = NULL;
    if (fn == NULL)
    {
        next_symbol("open", &fn, sizeof(fn));
    }
    return fn;
}

static ioctl_fn real_ioctl(void)
{
    static ioctl_fn fn = NULL;
    if (fn == NULL)
    {
        next_symbol("ioctl", &fn, sizeof(fn));
    }
    return fn;
}

static write_fn real_write(void)
{
    static write_fn fn = NULL;
    if (fn == NULL)
    {
        next_symbol("write", &fn, sizeof(fn));
    }
    return fn;
}

static close_fn real_close(void)
{
    static close_fn fn = NULL;
    if (fn == NULL)
    {
        next_symbol("close", &fn, sizeof(fn));
    }
    return fn;
}

// Resolves the libc functions when the library is loaded, so that the pass-through path
// does not call dlsym() later, e.g. in a signal handler.
static void resolve_libc_functions(void) __attribute__((constructor));

static void resolve_libc_functions(void)
{
    (void)real_open();
    (void)real_ioctl();
    (void)real_write();
    (void)real_close();
}

// Returns whether `fd` is the descriptor of the fake device, without taking g_lock.
static int is_device_fd(int fd)
{
    return (fd >= 0) && (fd == atomic_load(&g_device_fd));
}

// Appends one event line to the log. The caller holds g_lock.
static void log_event(const char* format, ...) __attribute__((format(printf, 1, 2)));

static void log_event(const char* format, ...)
{
    if (g_log_fd < 0)
    {
        const char* path = getenv("FAKE_WATCHDOG_LOG");
        if (path == NULL)
        {
            return;
        }
        g_log_fd = real_open()(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
        if (g_log_fd < 0)
        {
            return;
        }
    }
    char line[160];
    int length = snprintf(line, sizeof(line), "%lld ", (long long)now_ms());
    va_list args;
    va_start(args, format);
    length += vsnprintf(line + length, sizeof(line) - (size_t)length - 1U, format, args);
    va_end(args);
    if (length > (int)sizeof(line) - 2)
    {
        length = (int)sizeof(line) - 2;
    }
    line[length++] = '\n';
    (void)real_write()(g_log_fd, line, (size_t)length);
}

static int is_device_path(const char* path)
{
    const char* device = getenv("FAKE_WATCHDOG_DEVICE");
    return (path != NULL) && (device != NULL) && (strcmp(path, device) == 0);
}

int open(const char* path, int flags, ...)
{
    mode_t mode = 0;
    if ((flags & O_CREAT) != 0)
    {
        va_list args;
        va_start(args, flags);
        mode = (mode_t)va_arg(args, int);
        va_end(args);
    }
    if (!is_device_path(path))
    {
        return real_open()(path, flags, mode);
    }
    const int fd = real_open()("/dev/null", (flags & O_CLOEXEC) | O_WRONLY);
    pthread_mutex_lock(&g_lock);
    g_timeout_ms = INITIAL_TIMEOUT_MS;
    g_last_keepalive_ms = now_ms();
    log_event("open pid=%d", (int)getpid());
    atomic_store(&g_device_fd, fd);
    pthread_mutex_unlock(&g_lock);
    return fd;
}

int ioctl(int fd, ioctl_request_t request, ...)
{
    va_list args;
    va_start(args, request);
    void* argument = va_arg(args, void*);
    va_end(args);

    if (!is_device_fd(fd))
    {
        return real_ioctl()(fd, request, argument);
    }
    pthread_mutex_lock(&g_lock);
    if (!is_device_fd(fd))
    {
        pthread_mutex_unlock(&g_lock);
        return real_ioctl()(fd, request, argument);
    }
    int32_t* value = (int32_t*)argument;
    int result = 0;
    if (request == (ioctl_request_t)WDIOC_KEEPALIVE)
    {
        g_last_keepalive_ms = now_ms();
        log_event("keepalive");
    }
    else if ((request == (ioctl_request_t)WDIOC_GETTIMEOUT) && (value != NULL))
    {
        *value = g_timeout_ms / TIMEOUT_UNIT_MS;
        log_event("gettimeout_ms %d", (int)g_timeout_ms);
    }
    else if ((request == (ioctl_request_t)WDIOC_GETTIMELEFT) && (value != NULL))
    {
        int64_t left = g_timeout_ms - (now_ms() - g_last_keepalive_ms);
        left = (left < 0) ? 0 : left;
        *value = (int32_t)(left / TIMEOUT_UNIT_MS);
        log_event("gettimeleft_ms %lld", (long long)left);
    }
    else if ((request == (ioctl_request_t)WDIOC_SETTIMEOUT) && (value != NULL))
    {
        g_timeout_ms = *value * TIMEOUT_UNIT_MS;
        g_last_keepalive_ms = now_ms();
        log_event("settimeout_ms %d", (int)g_timeout_ms);
    }
    else if ((request == (ioctl_request_t)WDIOC_SETOPTIONS) && (value != NULL))
    {
        log_event("setoptions 0x%x", (unsigned)*value);
    }
    else
    {
        log_event("unsupported_ioctl 0x%lx", (unsigned long)request);
        errno = ENOTTY;
        result = -1;
    }
    pthread_mutex_unlock(&g_lock);
    return result;
}

ssize_t write(int fd, const void* buffer, size_t count)
{
    if (!is_device_fd(fd))
    {
        return real_write()(fd, buffer, count);
    }
    pthread_mutex_lock(&g_lock);
    if (!is_device_fd(fd))
    {
        pthread_mutex_unlock(&g_lock);
        return real_write()(fd, buffer, count);
    }
    log_event("write %zu", count);
    pthread_mutex_unlock(&g_lock);
    return (ssize_t)count;
}

int close(int fd)
{
    if (is_device_fd(fd))
    {
        pthread_mutex_lock(&g_lock);
        if (is_device_fd(fd))
        {
            log_event("close");
            atomic_store(&g_device_fd, -1);
        }
        pthread_mutex_unlock(&g_lock);
    }
    return real_close()(fd);
}
