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
"""Config substitutions shared by the root and non-root sandbox options tests."""

# RLIMIT_FSIZE is not supported on QNX 8, so it is removed from the config.
# See https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.utilities/topic/k/ksh.html#ksh__ulimit
# ulimit -f: "QNX OS currently doesn't support this limit."
QNX_UNSUPPORTED_RLIMITS = {
    '                    "--rlimit-fsize=104857600,unlimited",\n': "",
    '                        "RLIMIT_FSIZE": {\n' +
    '                            "soft": 104857600,\n' +
    '                            "hard": "unlimited"\n' +
    "                        },\n": "",
}
