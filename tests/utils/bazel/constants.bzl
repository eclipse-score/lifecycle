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

# Default installation prefix for test binaries on target systems.
# Change this value to relocate all test binaries to a different base path.
# Note that if any directory other than /tmp is used, you must also use the
# --sandbox_writable_path=/your/test/path argument
SCORE_TEST_INSTALL_PREFIX = "/tmp"

# Uid and gid of the unprivileged user the tests run the Launch Manager as.
# Handed to the tests with --score-test-uid and written into the generated
# launch manager configuration and security policy.
SCORE_TEST_UID = "1000"

# QNX security type the tests start the Launch Manager as (`on -T`). The type is declared in
# quality/security/secpol.txt. Handed to the tests with --launch-manager-type.
SCORE_SECPOL_TYPE = "score_lifecycle_t"
