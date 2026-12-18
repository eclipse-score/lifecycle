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

// Records the file descriptors this process inherited from the Launch Manager. The Launch Manager offers its
// control service while other components are already being started, so every descriptor mw::com opens must be
// close-on-exec. Usage: fd_check <output file>.

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace
{

/// @brief Highest descriptor worth probing. /proc/self/fd does not exist on QNX, so the descriptors are probed.
int maxFd()
{
    constexpr long kFallback{1024};
    constexpr long kLimit{4096};
    const long open_max = ::sysconf(_SC_OPEN_MAX);
    return static_cast<int>(std::min(open_max > 0 ? open_max : kFallback, kLimit));
}

}  // namespace

int main(int argc, char* argv[])
{
    if (argc != 2)
    {
        std::fputs("Usage: fd_check <output file>\n", stderr);
        return EXIT_FAILURE;
    }

    std::string inherited;
    // The standard streams are handed over on purpose.
    for (int fd = STDERR_FILENO + 1; fd < maxFd(); ++fd)
    {
        if (::fcntl(fd, F_GETFD) != -1)
        {
            inherited += (inherited.empty() ? "" : " ") + std::to_string(fd);
        }
    }

    // Written at once through a temporary, so that a reader never sees a partial list.
    const std::string temporary_file = std::string{argv[1]} + ".tmp";
    std::FILE* const file = std::fopen(temporary_file.c_str(), "w");
    if (file == nullptr)
    {
        std::perror("Failed to create the file for the inherited file descriptors");
        return EXIT_FAILURE;
    }
    const bool written = std::fputs(inherited.c_str(), file) >= 0;
    const bool closed = std::fclose(file) == 0;
    if (!written || !closed || std::rename(temporary_file.c_str(), argv[1]) != 0)
    {
        std::perror("Failed to record the inherited file descriptors");
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
