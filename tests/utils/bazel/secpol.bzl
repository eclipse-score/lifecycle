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
"""Rules for QNX security policies."""

load("@bazel_skylib//rules:common_settings.bzl", "BuildSettingInfo")

_SDP_HOST_DIR = "host/linux/x86_64"
_SDP_TARGET_DIR = "target/qnx"

def _secpol_compile_impl(ctx):
    sdp_files = ctx.files.sdp
    compiler = None
    for f in sdp_files:
        if f.path.endswith("{}/usr/bin/secpolcompile".format(_SDP_HOST_DIR)):
            compiler = f
            break
    if compiler == None:
        fail("secpolcompile not found in {}".format(ctx.attr.sdp.label))

    # SDP root = everything before "host/linux/x86_64/usr/bin/secpolcompile".
    sdp_root = compiler.path[:-len("{}/usr/bin/secpolcompile".format(_SDP_HOST_DIR)) - 1]

    out = ctx.actions.declare_file(ctx.attr.out if ctx.attr.out else ctx.label.name + ".bin")

    args = ctx.actions.args()
    if ctx.attr.event_file:
        args.add("-e")
    if ctx.attr.mutable:
        args.add("-m")
    if ctx.attr.policy_id:
        args.add("-p", ctx.attr.policy_id)
    args.add("-o", out)
    args.add_all(ctx.files.srcs)

    # Same license setup as rules_imagefs: the sandbox mounts ~/.qnx read-only, so
    # the license lockfile cannot be created there. Use a writable config dir
    # (/var/tmp is made writable via --sandbox_writable_path) and the shared
    # license file instead.
    env = {
        "QNX_HOST": "{}/{}".format(sdp_root, _SDP_HOST_DIR),
        "QNX_TARGET": "{}/{}".format(sdp_root, _SDP_TARGET_DIR),
        "QNX_CONFIGURATION_EXCLUSIVE": "/var/tmp/.qnx",
        "QNX_SHARED_LICENSE_FILE": "/opt/score_qnx/license/licenses",
    }
    for var in ("QNXLM_LICENSE_FILE", "LM_LICENSE_FILE"):
        val = ctx.configuration.default_shell_env.get(var, "")
        if val:
            env[var] = val

    ctx.actions.run(
        executable = compiler,
        arguments = [args],
        inputs = depset(ctx.files.srcs, transitive = [depset(sdp_files)]),
        outputs = [out],
        env = env,
        mnemonic = "SecpolCompile",
        progress_message = "Compiling QNX security policy %{label}",
    )
    return [DefaultInfo(files = depset([out]))]

secpol_compile = rule(
    implementation = _secpol_compile_impl,
    attrs = {
        "srcs": attr.label_list(
            allow_files = True,
            mandatory = True,
            doc = "Security policy source files (.pol).",
        ),
        "sdp": attr.label(
            default = Label("@score_qcc_x86_64_toolchain_pkg//:all_files"),
            doc = "QNX SDP package providing the host secpolcompile binary.",
        ),
        "out": attr.string(doc = "Output file name. Defaults to <name>.bin."),
        "policy_id": attr.string(doc = "Policy id passed via -p."),
        "mutable": attr.bool(doc = "Pass -m: allow later policy versions to be pushed to procnto."),
        "event_file": attr.bool(doc = "Pass -e: emit a secpolgenerate event file instead of a binary policy."),
    },
    doc = """Compiles security policy sources into a binary policy (e.g. secpol.bin).

secpolcompile performs a QNX license check. Like rules_imagefs, the action uses
QNX_CONFIGURATION_EXCLUSIVE=/var/tmp/.qnx and the shared license file
/opt/score_qnx/license/licenses, so no HOME / --action_env is needed.""",
)

def _secpol_type_file_impl(ctx):
    out = ctx.actions.declare_file(ctx.label.name + ".txt")
    ctx.actions.write(out, ctx.attr.setting[BuildSettingInfo].value)
    return [DefaultInfo(files = depset([out]))]

secpol_type_file = rule(
    implementation = _secpol_type_file_impl,
    attrs = {
        "setting": attr.label(
            mandatory = True,
            providers = [BuildSettingInfo],
            doc = "string_flag holding the security type name.",
        ),
    },
    doc = "Writes the value of a string_flag (a QNX security type name) to a file.",
)
