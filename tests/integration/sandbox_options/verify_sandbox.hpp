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

#ifndef TESTS_INTEGRATION_SANDBOX_OPTIONS_VERIFY_SANDBOX_HPP
#define TESTS_INTEGRATION_SANDBOX_OPTIONS_VERIFY_SANDBOX_HPP

#include <fcntl.h>
#include <gtest/gtest.h>
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <array>
#include <climits>
#include <cstdint>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#if defined(__QNX__)
#include <sys/neutrino.h>
#endif

namespace sandbox_options
{

/// @brief Expected sandbox option values to verify against the process' applied state.
///
/// Every value is optional: a value that is not set is not verified. This lets a component leave
/// an option unset (e.g. no working directory) without the verification flagging it.
struct AffinityExpectation
{
    /// @brief Special case for "all", as this depends on the number of CPU cores
    /// of the machine executing the test
    bool all_cpus;
    std::uint64_t mask;
};

/// @brief One expected POSIX resource limit
struct RlimitExpectation
{
    int resource;
    std::string name;
    rlim_t soft;
    rlim_t hard;
};

struct ExpectedValues
{
    std::optional<int> policy;
    std::optional<int> priority;
    std::optional<uid_t> uid;
    std::optional<gid_t> gid;
    std::optional<std::vector<gid_t>> supplementary_groups;
    std::optional<std::string> working_dir;
    std::optional<AffinityExpectation> affinity;
    std::vector<RlimitExpectation> rlimits;
    std::optional<mode_t> umask;
};

inline const char* policy_name(const int policy)
{
    switch (policy)
    {
        case SCHED_FIFO:
            return "SCHED_FIFO";
        case SCHED_RR:
            return "SCHED_RR";
        case SCHED_OTHER:
            return "SCHED_OTHER";
        default:
            return "UNKNOWN";
    }
}

/// @brief Turn an accumulated failure description into a gtest result.
/// @return AssertionSuccess if 'failures' is empty, otherwise AssertionFailure carrying its text.
inline ::testing::AssertionResult to_result(std::ostringstream& failures)
{
    if (failures.tellp() != std::ostringstream::pos_type(0))
    {
        return ::testing::AssertionFailure() << failures.str();
    }
    return ::testing::AssertionSuccess();
}

/// @brief Verify that this process runs with the expected user and group id.
/// @param[in] expected_uid Expected user id; not verified when unset.
/// @param[in] expected_gid Expected group id; not verified when unset.
/// @return AssertionSuccess if every set expectation matches, otherwise AssertionFailure.
inline ::testing::AssertionResult verifyUidGid(
    const std::optional<uid_t> expected_uid,
    const std::optional<gid_t> expected_gid)
{
    std::ostringstream failures;

    if (expected_uid.has_value())
    {
        const uid_t current_uid = getuid();
        if (current_uid != *expected_uid)
        {
            failures << "Expected uid=" << *expected_uid << " but got uid=" << current_uid << "\n";
        }
    }

    if (expected_gid.has_value())
    {
        const gid_t current_gid = getgid();
        if (current_gid != *expected_gid)
        {
            failures << "Expected gid=" << *expected_gid << " but got gid=" << current_gid << "\n";
        }
    }

    return to_result(failures);
}

/// @brief Verify that every expected supplementary group is present in the process' group set.
/// @param[in] expected_groups Group ids that must all be present.
/// @return AssertionSuccess if every expected group is found, otherwise AssertionFailure.
inline ::testing::AssertionResult verifySupplementaryGroups(const std::vector<gid_t>& expected_groups)
{
    std::ostringstream failures;

    std::vector<gid_t> groups(256);
    const int count = getgroups(static_cast<int>(groups.size()), groups.data());
    if (count < 0)
    {
        failures << "Failed to get supplementary groups\n";
    }
    else if (static_cast<size_t>(count) > expected_groups.size())
    {
        failures << "More supplementary groups than expected! Expected: " << expected_groups.size()
                 << ", have: " << count;
    }
    else
    {
        groups.resize(static_cast<size_t>(count));
        for (const gid_t expected_group : expected_groups)
        {
            const bool found = std::find(groups.begin(), groups.end(), expected_group) != groups.end();
            if (!found)
            {
                failures << "Expected supplementary group " << expected_group << " not found (groups: [" << count
                         << " total)]\n";
            }
        }
    }

    return to_result(failures);
}

/// @brief Verify that the process runs with the expected soft and hard resource limit.
/// @param[in] expected The resource, its human-readable name (for failure messages), and the
///                     expected soft/hard bounds.
/// @return AssertionSuccess if both bounds match, otherwise AssertionFailure.
inline ::testing::AssertionResult verifyRlimit(const RlimitExpectation& expected)
{
    std::ostringstream failures;

    struct rlimit actual{};
    if (getrlimit(expected.resource, &actual) != 0)
    {
        failures << "Failed to get rlimit for " << expected.name << "\n";
        return to_result(failures);
    }

    if (actual.rlim_cur != expected.soft)
    {
        failures << expected.name << ": expected soft=" << expected.soft << " but got " << actual.rlim_cur << "\n";
    }
    if (actual.rlim_max != expected.hard)
    {
        failures << expected.name << ": expected hard=" << expected.hard << " but got " << actual.rlim_max << "\n";
    }

    return to_result(failures);
}

/// @brief Verify that the process' current working directory matches the expectation.
/// @param[in] expected_working_dir Expected absolute working directory.
/// @return AssertionSuccess if the working directory matches, otherwise AssertionFailure.
inline ::testing::AssertionResult verifyWorkingDir(const std::string& expected_working_dir)
{
    std::ostringstream failures;

    std::array<char, PATH_MAX> buf{};
    char* result = getcwd(buf.data(), buf.size());
    if (result == nullptr)
    {
        failures << "Failed to get current working directory\n";
    }
    else if (std::string(result) != expected_working_dir)
    {
        failures << "Expected working_dir=" << expected_working_dir << " but got cwd=" << result << "\n";
    }

    return to_result(failures);
}

/// @brief Verify that a file created by this process with mode 0666 gets the permissions left by the expected umask.
/// @param[in] expected_umask Expected file mode creation mask.
/// @return AssertionSuccess if the file permissions match, otherwise AssertionFailure.
inline ::testing::AssertionResult verifyUmask(const mode_t expected_umask)
{
    std::ostringstream failures;

    const std::string path = "/tmp/sandbox_options_umask_" + std::to_string(getpid());
    const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0)
    {
        failures << "Failed to create " << path << "\n";
        return to_result(failures);
    }

    struct stat file_stat{};
    const int stat_result = fstat(fd, &file_stat);
    static_cast<void>(close(fd));
    static_cast<void>(unlink(path.c_str()));
    if (stat_result != 0)
    {
        failures << "Failed to get the permissions of " << path << "\n";
        return to_result(failures);
    }

    const mode_t expected_mode = 0666 & ~expected_umask;
    const mode_t actual_mode = file_stat.st_mode & 0777;
    if (actual_mode != expected_mode)
    {
        failures << "Expected file mode=0" << std::oct << expected_mode << " but got 0" << actual_mode << std::dec
                 << "\n";
    }

    return to_result(failures);
}

/// @brief Verify that the process' current CPU affinity mask matches the expectation.
/// @param[in] expected_affinity Expected affinity mask, one bit per CPU.
/// @return AssertionSuccess if the affinity mask matches, otherwise AssertionFailure.
inline ::testing::AssertionResult verifyAffinity(const std::uint64_t expected_affinity)
{
    std::ostringstream failures;
    std::uint64_t current_affinity = 0;
    constexpr int kCores = 64;

#if defined(__QNX__)
    constexpr int kSize = RMSK_SIZE(kCores);
    struct
    {
        int size;
        unsigned runmask[kSize];
        unsigned inherit_mask[kSize];
    } tm{kSize, {}, {}};

    // Calling ThreadCtl with an empty mask will only retrieve the current run mask without changing it.
    if (ThreadCtl(_NTO_TCTL_RUNMASK_GET_AND_SET_INHERIT, &tm) != 0)
    {
        failures << "Failed to get CPU affinity\n";
        return to_result(failures);
    }

    for (int cpu = 0; cpu < kCores; ++cpu)
    {
        if (RMSK_ISSET(cpu, tm.runmask))
        {
            current_affinity |= (std::uint64_t{1} << cpu);
        }
    }
#else
    cpu_set_t cpu_set;
    CPU_ZERO(&cpu_set);
    if (sched_getaffinity(0, sizeof(cpu_set), &cpu_set) != 0)
    {
        failures << "Failed to get CPU affinity\n";
        return to_result(failures);
    }

    // Fold the cpu_set_t into a 64-bit mask, one bit per CPU, to compare against the CLI value.
    for (int cpu = 0; cpu < kCores; ++cpu)
    {
        if (CPU_ISSET(cpu, &cpu_set))
        {
            current_affinity |= (std::uint64_t{1} << cpu);
        }
    }
#endif

    if (current_affinity != expected_affinity)
    {
        failures << "Expected affinity=0x" << std::hex << expected_affinity << " but got affinity=0x"
                 << current_affinity << std::dec << "\n";
    }

    return to_result(failures);
}

/// @brief Verify that the current CPU affinity mask includes every online CPU.
inline ::testing::AssertionResult verifyAffinityAllCpus()
{
    const long available_cpus = sysconf(_SC_NPROCESSORS_ONLN);
    if ((available_cpus <= 0) || (available_cpus > 64))
    {
        return ::testing::AssertionFailure() << "Unsupported number of available CPUs: " << available_cpus;
    }

    const auto expected_affinity = (std::uint64_t{1} << available_cpus) - 1U;
    return verifyAffinity(expected_affinity);
}

/// @brief Verify that the calling thread runs with the expected scheduling policy and priority.
///
/// Scheduling is always verified. When no explicit policy/priority is configured the check runs
/// against the launch manager's defaults: SCHED_OTHER, at the minimum priority for the effective
/// policy (sched_get_priority_min(): 1 for SCHED_FIFO/SCHED_RR, 0 for SCHED_OTHER).
///
/// @param[in] expected_policy Expected scheduling policy; defaults to SCHED_OTHER when unset.
/// @param[in] expected_priority Expected scheduling priority; defaults to the policy minimum when unset.
/// @param[in] context Human readable name of the thread, used in failure messages.
/// @return AssertionSuccess if policy and priority match, otherwise AssertionFailure.
inline ::testing::AssertionResult verifyScheduling(
    const std::optional<int> expected_policy,
    const std::optional<int> expected_priority,
    const std::string& context)
{
    std::ostringstream failures;

    int policy = -1;
    sched_param param{};
    const int result = pthread_getschedparam(pthread_self(), &policy, &param);
    if (result != 0)
    {
        // 'policy' was not written, so it is still the sentinel -1. Bail out before it can reach
        // sched_get_priority_min() below (which would return -1 and set errno=EINVAL).
        failures << context << ": pthread_getschedparam failed rc=" << result << "\n";
        return to_result(failures);
    }

    const int effective_policy = expected_policy.value_or(SCHED_OTHER);
    if (policy != effective_policy)
    {
        failures << context << ": Expected scheduling policy=" << policy_name(effective_policy)
                 << (expected_policy.has_value() ? "" : " (default)") << " but got " << policy_name(policy) << "\n";
    }

    const int effective_priority = expected_priority.value_or(sched_get_priority_min(effective_policy));
    if (param.sched_priority != effective_priority)
    {
        failures << context << ": Expected scheduling priority=" << effective_priority
                 << (expected_priority.has_value() ? "" : " (default)") << " but got " << param.sched_priority << "\n";
    }

    return to_result(failures);
}

}  // namespace sandbox_options

#endif  // TESTS_INTEGRATION_SANDBOX_OPTIONS_VERIFY_SANDBOX_HPP
