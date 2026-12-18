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

// Reports the file descriptors this process inherited from the Launch Manager.
//
// Usage: fd_check <result_file>
//
// The result file lists one inherited fd per line, so an empty file means that nothing leaked. A line starts with
// the fd number, followed by what it refers to where the OS tells (Linux). The file is renamed into place when
// complete, so a reader never sees a partial list.

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace
{

// Bounded, because the limit may be huge or unlimited.
constexpr long kMaxFdsToProbe = 4096;
constexpr long kFallbackFdLimit = 1024;

/// What the fd refers to, or an empty string if unknown.
std::string describe(const int fd)
{
    char target[PATH_MAX + 1]{};
    const std::string link = "/proc/self/fd/" + std::to_string(fd);
    const ssize_t length = ::readlink(link.c_str(), target, PATH_MAX);
    return (length > 0) ? std::string{target, static_cast<std::size_t>(length)} : std::string{};
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        std::fprintf(stderr, "Usage: %s <result_file>\n", argv[0]);
        return EXIT_FAILURE;
    }

    // Probe before opening anything, so the fd of the result file is never reported.
    const long open_max = ::sysconf(_SC_OPEN_MAX);
    const long fd_limit = (open_max > 0) ? std::min(open_max, kMaxFdsToProbe) : kFallbackFdLimit;

    std::string inherited;
    for (int fd = STDERR_FILENO + 1; fd < fd_limit; ++fd)
    {
        if (::fcntl(fd, F_GETFD) != -1)
        {
            const std::string target = describe(fd);
            inherited += std::to_string(fd) + (target.empty() ? "" : " " + target) + "\n";
        }
    }

    const std::string result_file{argv[1]};
    const std::string temporary_file = result_file + ".tmp";

    std::FILE* const file = std::fopen(temporary_file.c_str(), "w");
    if (file == nullptr)
    {
        std::perror("fd_check: cannot create the result file");
        return EXIT_FAILURE;
    }
    const bool written = std::fputs(inherited.c_str(), file) >= 0;
    const bool closed = std::fclose(file) == 0;
    if (!written || !closed || std::rename(temporary_file.c_str(), result_file.c_str()) != 0)
    {
        std::perror("fd_check: cannot write the result file");
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
