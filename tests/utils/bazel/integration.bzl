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
load("@rules_pkg//pkg:mappings.bzl", "pkg_attributes", "pkg_files")
load("@rules_pkg//pkg:tar.bzl", "pkg_tar")
load("@score_itf//:defs.bzl", "py_itf_test")
load("@score_lifecycle_pip//:requirements.bzl", "all_requirements")
load("//:defs.bzl", "launch_manager_config")
load("//tests/utils/bazel:constants.bzl", "SCORE_SECPOL_TYPE", "SCORE_TEST_INSTALL_PREFIX", "SCORE_TEST_UID")

DEFAULT_QEMU_CONFIG = "//config:qemu_config"
DEFAULT_QEMU_IMAGE = "//config:qemu_image"
DEFAULT_DOCKER_IMAGE_TARGET = "@score_lifecycle//tests/utils/environments/x86_64-linux"
DEFAULT_DOCKER_IMAGE_TAG = "score_itf_examples:latest"
DEFAULT_MW_COM_CONFIG_EXTRA_SRCS = []

NO_SANITIZER_CONSTRAINTS = [
    Label("@score_cpp_policies//sanitizers/constraints:no_asan"),
    Label("@score_cpp_policies//sanitizers/constraints:no_ubsan"),
    Label("@score_cpp_policies//sanitizers/constraints:no_lsan"),
]

def integration_test(
        name,
        srcs,
        binaries,
        files = [],
        config = None,
        install_prefix = SCORE_TEST_INSTALL_PREFIX,
        install_name = None,
        qemu_config = DEFAULT_QEMU_CONFIG,
        qemu_image = DEFAULT_QEMU_IMAGE,
        docker_image_target = DEFAULT_DOCKER_IMAGE_TARGET,
        docker_image_tag = DEFAULT_DOCKER_IMAGE_TAG,
        plugins = [],
        mw_com_config_extra_srcs = DEFAULT_MW_COM_CONFIG_EXTRA_SRCS,
        **kwargs):
    """Creates an integration test.

    Test binaries and all required dependencies are made available.

    This macro will create a few build targets which you may find useful:
        :environment: A tarball of all the files in the test environment
        :config: The launch manager configuration
        :(name): Runs the test script

    Note:
        We currently support calling this macro from user modules to allow
        score_lifecycle integration tests to be executed in other repositories.
        This only works when bazel labels are absolute. We ensure labels
        start with "@score_lifecycle//" to ensure they can be resolved from user
        modules.

    Args:
        name: Name of the test
        srcs: The test script
        binaries: The binaries under test
        files: Additional files deployed to the test's etc/ directory
        config: Launch manager configuration file
        install_prefix: Installation prefix for the test environment
        install_name: Directory name below `<install_prefix>/tests` the test is installed to.
            Defaults to `name`. Set it when tests share a configuration with a fixed `bin_dir`.
        qemu_config: QEMU configuration file used by the QEMU test target.
            Defaults to the `//config:qemu_config` label flag.
        qemu_image: QEMU image used by the QEMU test target.
            Defaults to the `//config:qemu_image` label flag.
        docker_image_target: Docker image used by the
            `//config:integration_docker` variant of this test.
        docker_image_tag: `repo_tags` value for the image at `docker_image_target`.
        plugins: Additional bazel plugins used by the test.
        mw_com_config_extra_srcs: List of extra mw::com configuration files
          required for test (default: [])
        **kwargs: Miscellaneous arguments passed through to `py_itf_test`
    """

    install_name = install_name or name
    bin_pkg_name = "{}_binaries_pkg".format(name)
    lm_config_name = "{}_lm_config".format(name)
    lm_config_pkg_name = "{}_lm_config_pkg".format(name)
    mw_com_config_pkg_name = "{}_mw_com_config_pkg".format(name)
    files_pkg_name = "{}_files_pkg".format(name)
    test_tar_name = "{}_test_tar".format(name)

    pkg_files(
        name = bin_pkg_name,
        srcs = binaries,
        attributes = pkg_attributes(mode = "0555"),
        prefix = "tests/{}".format(install_name),
    )

    if config:
        launch_manager_config(
            name = lm_config_name,
            config = config,
            flatbuffer_out_dir = "etc",
        )
        pkg_files(
            name = lm_config_pkg_name,
            srcs = [":{}".format(lm_config_name)],
            prefix = "tests/{}".format(install_name),
            attributes = pkg_attributes(mode = "0400"),
        )

    pkg_files(
        name = mw_com_config_pkg_name,
        srcs = ["@score_lifecycle//tests/utils/environments:mw_com_config.json"] + mw_com_config_extra_srcs,
        prefix = "tests/{}/etc".format(install_name),
        attributes = pkg_attributes(mode = "0400"),
    )

    pkg_files(
        name = files_pkg_name,
        srcs = files,
        prefix = "tests/{}/etc".format(name),
        attributes = pkg_attributes(mode = "0644"),
    )

    pkg_tar(
        name = test_tar_name,
        srcs = [":{}".format(bin_pkg_name)] +
               ([":{}".format(lm_config_pkg_name)] if config else []) +
               [":{}".format(mw_com_config_pkg_name), ":{}".format(files_pkg_name)],
        # tests are incompatible with sanitizers so also
        # dont build the tars
        target_compatible_with = NO_SANITIZER_CONSTRAINTS,
    )

    # sanitizers make the CI fail https://github.com/eclipse-score/lifecycle/issues/1015
    # bazel rejects duplicate labels, so skip constraints the test already adds
    extra_target_compatible_with = kwargs.pop("target_compatible_with", [])
    user_labels = [Label(t) for t in extra_target_compatible_with]
    extra_target_compatible_with = extra_target_compatible_with + [
        c
        for c in NO_SANITIZER_CONSTRAINTS
        if c not in user_labels
    ]
    linux = "@platforms//os:linux"
    qnx = "@platforms//os:qnx"
    docker_os_constraint = [] if linux in extra_target_compatible_with else [linux]
    qemu_os_constraint = [] if qnx in extra_target_compatible_with else [qnx]

    final_deps = kwargs.pop("deps", []) + all_requirements + [
        "@score_tooling//python_basics/score_pytest:attribute_plugin",
        "@score_lifecycle//tests/utils/testing_utils",
    ]
    final_data = kwargs.pop("data", []) + [":{}".format(test_tar_name)] + select({
        "//config:integration_docker": [
            docker_image_target,
        ],
        "//config:integration_qemu": [
            qemu_config,
            qemu_image,
            "@score_lifecycle//tests:secpol",
        ],
        "//conditions:default": [],
    })
    final_args = kwargs.pop("args", []) + [
        "-p attribute_plugin",
        "--score-test-binary-path=$(location :{})".format(test_tar_name),
        "--score-test-remote-directory={}/tests/{}".format(install_prefix, install_name),
        "--score-test-uid={}".format(SCORE_TEST_UID),
    ] + select({
        "//config:integration_docker": [
            "--docker-image-bootstrap=$(location {})".format(docker_image_target),
            "--docker-image={}".format(docker_image_tag),
            "--score-system=linux",
        ],
        "//config:integration_qemu": [
            "--qemu-config=$(location {})".format(qemu_config),
            "--qemu-image=$(location {})".format(qemu_image),
            "--score-system=qnx",
            # Checks the policy secpolgenerate recorded during the test (skipped on images without it).
            "--secpolgenerate",
            "--score-expected-secpol=$(location @score_lifecycle//tests:secpol)",
            "--launch-manager-type={}".format(SCORE_SECPOL_TYPE),
        ],
        "//config:integration_host": [
            "--local-dir=/tmp/score_itf_host/{}".format(name),
            "--score-system=linux",
        ],
    })
    final_plugins = plugins + ["@score_lifecycle//tests/utils/plugins:integration_plugin"] + select({
        "//config:integration_docker": ["@score_itf//score/itf/plugins:docker_plugin"],
        "//config:integration_qemu": ["@score_itf//score/itf/plugins:qemu_plugin"],
        "//config:integration_host": ["@score_lifecycle//tests/utils/plugins:localhost_plugin"],
    })

    # The QEMU plugin uses a hardcoded port so we can only run one test at a time.
    # See https://github.com/eclipse-score/itf/issues/125.
    # However we should not unnecessarily slow down Docker tests by adding the
    # exclusive tag all the time. Bazel does not allow select() to be used in tags.
    # So we have to create two separate targets and skip whichever is not needed.

    py_itf_test(
        name = name,
        srcs = srcs,
        tags = kwargs.pop("tags", []) + [
            "integration",
        ],
        deps = final_deps,
        data = final_data,
        args = final_args,
        plugins = final_plugins,
        target_compatible_with = extra_target_compatible_with + select({
            "//config:integration_docker": docker_os_constraint,
            "//config:integration_host": [],
            "//conditions:default": ["@platforms//:incompatible"],
        }),
        **kwargs
    )

    py_itf_test(
        name = "{}_qemu".format(name),
        srcs = srcs,
        tags = kwargs.pop("tags", []) + [
            "exclusive",  # The QEMU plugin uses a hardcoded port so we can only run one test at a time.
            "integration",
        ],
        deps = final_deps,
        data = final_data,
        args = final_args,
        plugins = final_plugins,
        target_compatible_with = extra_target_compatible_with + select({
            "//config:integration_qemu": qemu_os_constraint,
            "//conditions:default": ["@platforms//:incompatible"],
        }),
        **kwargs
    )

def _watchdog_transition_impl(_settings, attr):
    return {"//config:watchdog_impl": str(attr.watchdog)}

_watchdog_transition = transition(
    implementation = _watchdog_transition_impl,
    inputs = [],
    outputs = ["//config:watchdog_impl"],
)

def _launch_manager_with_watchdog_impl(ctx):
    # The file keeps the name `launch_manager`, which integration_test installs it as.
    launch_manager = ctx.attr._launch_manager[0][DefaultInfo].files_to_run.executable
    return [DefaultInfo(files = depset([launch_manager]))]

launch_manager_with_watchdog = rule(
    implementation = _launch_manager_with_watchdog_impl,
    doc = "The `launch_manager` binary built with `watchdog` as `//config:watchdog_impl`, without changing it for other targets.",
    attrs = {
        "watchdog": attr.label(
            mandatory = True,
            doc = "cc_library that implements //score/launch_manager:watchdog_interface_cc.",
        ),
        "_launch_manager": attr.label(
            default = "//score/launch_manager",
            cfg = _watchdog_transition,
        ),
    },
)
