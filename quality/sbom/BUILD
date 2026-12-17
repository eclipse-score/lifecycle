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

# Product SBOM (Software Bill of Materials). See README.md for details.

load("@score_sbom//:defs.bzl", "sbom")

sbom(
    name = "sbom_product",
    component_license = "Apache-2.0",
    component_name = "score_lifecycle",
    module_lockfiles = ["//:MODULE.bazel.lock"],
    tags = ["manual"],
    targets = [
        "//score/health_monitor:health_monitoring_cc",
        "//score/health_monitor:health_monitoring_rust",
        "//score/launch_manager:launch_manager",
        "//score/launch_manager:lifecycle_cc",
        "//score/launch_manager:lifecycle_rust",
    ],
    visibility = ["//visibility:public"],
)
