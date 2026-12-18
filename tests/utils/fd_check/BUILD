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

load("@rules_cc//cc:cc_binary.bzl", "cc_binary")

# Writes the fds it inherited to a file. Used to check that the Launch Manager
# does not leak its own fds, such as those of mw::com, into the processes it starts.
cc_binary(
    name = "fd_check",
    srcs = ["fd_check.cpp"],
    visibility = ["//tests:__subpackages__"],
)
