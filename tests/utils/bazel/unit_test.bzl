# *******************************************************************************
# Copyright (c) 2026 Contributors to the Eclipse Foundation
#
# See the NOTICE file(s) distributed with this work for additional
# information regarding copyright ownership.
#
# This program and the accompanying materials are made available under the
# terms of the Apache License Version 2.0 which is available at
# https://www.apache.org/licenses/LICENSE-2.0
#
# SPDX-License-Identifier: Apache-2.0
# *******************************************************************************
"""Bazel macros for LCM unit tests."""

load("@rules_cc//cc:defs.bzl", "cc_test")
load("@rules_rust//rust:defs.bzl", "rust_test")
load("@score_qnx_unit_tests//:defs.bzl", "cc_test_qnx", "rust_test_qnx")

def _forwarding_test_impl(ctx):
    actual = ctx.attr.actual
    default_info = actual[DefaultInfo]
    executable = default_info.files_to_run.executable

    # Build the exec command with resolved file paths from forwarded_args
    parts = [executable.short_path]
    for f in ctx.files.forwarded_files:
        parts.append('"{}"'.format(f.short_path))
    parts.append('"$@"')

    out = ctx.actions.declare_file(ctx.label.name)
    ctx.actions.write(
        output = out,
        content = "#!/bin/bash\nexec {}\n".format(" ".join(parts)),
        is_executable = True,
    )

    runfiles = ctx.runfiles(files = [executable] + ctx.files.forwarded_files)
    if default_info.default_runfiles:
        runfiles = runfiles.merge(default_info.default_runfiles)
    if default_info.data_runfiles:
        runfiles = runfiles.merge(default_info.data_runfiles)

    for d in ctx.attr.forwarded_files:
        di = d[DefaultInfo]
        if di.default_runfiles:
            runfiles = runfiles.merge(di.default_runfiles)

    return [
        DefaultInfo(
            executable = out,
            runfiles = runfiles,
        ),
        # Coverage information
        ctx.attr.instrumented_test[InstrumentedFilesInfo],
    ]

_forwarding_test = rule(
    implementation = _forwarding_test_impl,
    test = True,
    attrs = {
        "actual": attr.label(
            mandatory = True,
            cfg = "target",
        ),
        "forwarded_files": attr.label_list(
            doc = "Files to pass as positional args to the actual test executable, in order.",
            default = [],
            allow_files = True,
        ),
        "instrumented_test": attr.label(
            doc = "The cc_test/rust_test whose coverage information is reported for this test.",
            mandatory = True,
            providers = [InstrumentedFilesInfo],
        ),
        # Implicit dependencies used by Bazel to generate coverage reports.
        "_lcov_merger": attr.label(
            default = configuration_field(fragment = "coverage", name = "output_generator"),
            executable = True,
            cfg = config.exec(exec_group = "test"),
        ),
        "_collect_cc_coverage": attr.label(
            default = "@bazel_tools//tools/test:collect_cc_coverage",
            executable = True,
            cfg = config.exec(exec_group = "test"),
        ),
    },
)

def cc_gtest_unit_test(name, target_compatible_with = [], tags = [], args = [], **kwargs):
    """
    Macro in order to declare a C++ unit test

    Args:
      name: Target name, to be forwarded to cc_unit_test and transitively to cc_test
      target_compatible_with: Forwarded to the public
      forwarding test target so that incompatible platforms are correctly skipped instead of
      being silently ignored. Calling an underlying platform specific target will circumvent this for obvious reasons.
      tags: Additional tags; it must not contain the tag unit, which is added automatically.
      args: Args of the test binary on Linux and in the QNX guest.
      **kwargs: Additional parameters to be forwarded to cc_unit_test and transitively to cc_test. size and timeout
      cannot be provided and if tags is provided, it should not contain the tag unit.
      The following dependencies are already added to deps:
      "@score_baselibs//score/language/safecpp/coverage_termination_handler", and "@googletest//:gtest_main".
      The following toolchain features are already added to features: "aborts_upon_exception".

    Wrapper to create a cc_unit_test that provides the most common dependencies to be used in a unit test of an ASIL B
    application. If for whatever reason you need to have some other common dependency or you cannot follow the restrictions
    of cc_unit_test, do not think about changing this macro to provide an override. Instead, use directly cc_test.

    Like with cc_unit_test, toolchain features for compiler warnings still need to be provided. The reason why it is not
    provided is to prevent that from the outside it looks like for some target we provide and some not. We can only do that
    if we have this option for the other cc_library targets.
    """

    # Avoid mutating input arguments
    deps = [
        "@score_baselibs//score/language/safecpp/coverage_termination_handler",
        "@googletest//:gtest_main",
    ]
    deps += kwargs.pop("deps", [])

    features = [
        "aborts_upon_exception",
    ]
    features += kwargs.pop("features", [])

    if "unit" in tags:
        fail("'unit' tag already provided, please refrain from adding it manually.")

    name_linux = "{}_linux".format(name)
    name_qnx = "{}_qnx".format(name)

    cc_test(
        name = name_linux,
        size = "small",
        timeout = "short",
        features = features,
        deps = deps,
        tags = tags + ["manual"],
        **kwargs
    )

    kwargs.setdefault("visibility", [])

    cc_test_qnx(
        name = name_qnx,
        cc_test = name_linux,
        tags = tags + ["manual"],
    )

    _forwarding_test(
        name = name,
        actual = select({
            "@platforms//os:qnx": name_qnx,
            "//conditions:default": name_linux,
        }),
        forwarded_files = select({
            "@platforms//os:qnx": [
                "@score_qnx_unit_tests//src:init",
                ":{}_pkg_tar".format(name_qnx),
            ],
            "//conditions:default": [],
        }),
        instrumented_test = name_linux,
        target_compatible_with = target_compatible_with,
        args = args,
        tags = tags + ["unit"],
        visibility = kwargs["visibility"],
    )

def lm_cc_test(name, deps = [], target_compatible_with = [], tags = [], args = [], **kwargs):
    """Wrapper around cc_test that auto-registers the LCM assertion handler.

    All arguments are forwarded to cc_test unchanged. The assertion handler
    library is injected so that assertion failures in any unit test binary
    print a diagnostic message before aborting, without requiring any
    explicit setup call in test code.

    SCORE_LANGUAGE_FUTURECPP_ASSERT_LEVEL_DEBUG is also defined so that
    SCORE_LANGUAGE_FUTURECPP_ASSERT_DBG(_MESSAGE) checks actually compile in
    (they're a no-op otherwise, see score/language/futurecpp's assert.hpp),
    letting these invariants be exercised in unit tests.

    Args:
        name: Test target name.
        deps: Additional dependencies (assertion handler is appended automatically).
        target_compatible_with: Platform constraints of the public forwarding test.
        tags: Additional tags; it must not contain the tag unit, which is added automatically.
        args: Args of the test binary on Linux and in the QNX guest.
        **kwargs: Forwarded verbatim to cc_test.
    """
    if "unit" in tags:
        fail("'unit' tag already provided, please refrain from adding it manually.")

    name_linux = "{}_linux".format(name)
    name_qnx = "{}_qnx".format(name)

    cc_test(
        name = name_linux,
        size = "small",
        timeout = "short",
        deps = deps + ["//score/launch_manager/src/daemon/src/common:assertion_handler"],
        defines = kwargs.pop("defines", []) + ["SCORE_LANGUAGE_FUTURECPP_ASSERT_LEVEL_DEBUG"],
        tags = tags + ["manual"],
        **kwargs
    )

    kwargs.setdefault("visibility", [])

    cc_test_qnx(
        name = name_qnx,
        cc_test = name_linux,
        tags = tags + ["manual"],
    )

    _forwarding_test(
        name = name,
        actual = select({
            "@platforms//os:qnx": name_qnx,
            "//conditions:default": name_linux,
        }),
        forwarded_files = select({
            "@platforms//os:qnx": [
                "@score_qnx_unit_tests//src:init",
                ":{}_pkg_tar".format(name_qnx),
            ],
            "//conditions:default": [],
        }),
        instrumented_test = name_linux,
        target_compatible_with = target_compatible_with + select({
            "//config:unit_qemu": [],
            "//config:unit_host": [],
            "//conditions:default": ["@platforms//:incompatible"],
        }),
        args = args,
        tags = tags + ["unit"],
        visibility = kwargs["visibility"],
    )

def lm_rust_test(name, target_compatible_with = [], tags = [], args = [], **kwargs):
    """Wrapper around rust_test.

    Declares a Linux rust_test, a QNX counterpart and a public forwarding test that selects between them.

    Args:
      name: Target name of the public forwarding test.
      target_compatible_with: Platform constraints of the public forwarding test.
      tags: Additional tags; it must not contain the tag unit, which is added automatically.
      args: Args of the test binary on Linux and in the QNX guest.
      **kwargs: Additional parameters forwarded to rust_test.
    """
    if "unit" in tags:
        fail("'unit' tag already provided, please refrain from adding it manually.")

    name_linux = "{}_linux".format(name)
    name_qnx = "{}_qnx".format(name)

    rust_test(
        name = name_linux,
        size = "small",
        timeout = "short",
        tags = tags + ["manual"],
        **kwargs
    )

    kwargs.setdefault("visibility", [])

    rust_test_qnx(
        name = name_qnx,
        rust_test = name_linux,
        tags = tags + ["manual"],
    )

    _forwarding_test(
        name = name,
        actual = select({
            "@platforms//os:qnx": name_qnx,
            "//conditions:default": name_linux,
        }),
        forwarded_files = select({
            "@platforms//os:qnx": [
                "@score_qnx_unit_tests//src:init",
                ":{}_pkg_tar".format(name_qnx),
            ],
            "//conditions:default": [],
        }),
        instrumented_test = name_linux,
        target_compatible_with = target_compatible_with + select({
            "//config:unit_qemu": [],
            "//config:unit_host": [],
            "//conditions:default": ["@platforms//:incompatible"],
        }),
        args = args,
        tags = tags + ["unit"],
        visibility = kwargs["visibility"],
    )

def linker_wrap_symbols(symbols):
    """Convert symbol names to linker wrap flags.

    Args:
        symbols: List of symbol names to wrap.

    Returns:
        List of "-Wl,--wrap=<symbol>" linker options.
    """
    return ["-Wl,--wrap={}".format(s) for s in symbols]

# Every symbol wrapped by tests/utils/mocks/mock_syscalls.hpp; tests including it must link with all of them.
MOCK_SYSCALLS_WRAPPED_SYMBOLS = [
    "fork",
    "execve",
    "kill",
    "wait",
    "shm_open",
    "shm_unlink",
    "ftruncate",
    "access",
    "mmap",
    "munmap",
    "setpgid",
    "setsid",
    "setgid",
    "setuid",
    "sched_setscheduler",
    "chdir",
    "setrlimit",
    "getpid",
    "fcntl",
    "dup2",
    "sem_destroy",
    "msync",
    "close",
    "fstat",
    "clock_gettime",
    "clock_getres",
]
