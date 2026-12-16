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

test_suite(
    name = "integration",
    tests = [
        "//tests/integration/activation_queue",
        "//tests/integration/alive/alive_overflow",
        "//tests/integration/alive/cpp_alive",
        "//tests/integration/alive/rust_alive",
        "//tests/integration/complex_monitoring",
        "//tests/integration/component_activation_timeout",
        "//tests/integration/component_failure_during_switch",
        "//tests/integration/component_order",
        "//tests/integration/component_restart/recovery_exhausted:component_restart_recovery_exhausted",
        "//tests/integration/component_restart/recovery_succeeds:component_restart_recovery_succeeds",
        "//tests/integration/crash_ignores_dependents",
        "//tests/integration/crash_on_startup",
        "//tests/integration/explicit_fallback_request",
        "//tests/integration/fallback_run_target_failures/activation_failure:fallback_run_target_activation_failure",
        "//tests/integration/fallback_run_target_failures/activation_timeout:fallback_run_target_activation_timeout",
        "//tests/integration/fallback_run_target_failures/component_crash:fallback_run_target_component_crash",
        "//tests/integration/fallback_to_same_target_restarts",
        "//tests/integration/health_monitor:hm_feature",
        "//tests/integration/incorrect_config_non_reporting",
        "//tests/integration/invalid_config",
        "//tests/integration/lazy_check",
        "//tests/integration/lifecycle_lang_support",
        "//tests/integration/lm_fast_shutdown/basic:lm_fast_shutdown",
        "//tests/integration/lm_fast_shutdown/children_survive:lm_fast_shutdown_children_survive",
        "//tests/integration/lm_fast_shutdown/during_recovery:lm_fast_shutdown_during_recovery",
        "//tests/integration/lm_fast_shutdown/during_rt_switch:lm_fast_shutdown_during_rt_switch",
        "//tests/integration/lm_fast_shutdown/during_stop:lm_fast_shutdown_during_stop",
        "//tests/integration/lm_fast_shutdown/repeated:lm_fast_shutdown_repeated",
        "//tests/integration/lm_self_health_check",
        "//tests/integration/lm_shutdown_during_rt_switch",
        "//tests/integration/lm_shutdown_during_switch_to_off",
        "//tests/integration/lm_shutdown_request/basic:lm_shutdown_request",
        "//tests/integration/lm_shutdown_request/during_rt_switch:lm_shutdown_request_during_rt_switch",
        "//tests/integration/lm_shutdown_request/repeated:lm_shutdown_request_repeated",
        "//tests/integration/logs/activations:component_activation_log",
        "//tests/integration/logs/recovery:component_recovery_log",
        "//tests/integration/multi_start",
        "//tests/integration/parallel_launch",
        "//tests/integration/process_complex_rep_failure",
        "//tests/integration/process_crash_monitoring",
        "//tests/integration/process_fd_leak",
        "//tests/integration/process_launch_args",
        "//tests/integration/process_simple_rep_failure",
        "//tests/integration/process_wrong_binary_failure",
        "//tests/integration/qnx_lm_startup",
        "//tests/integration/ready_conditions/delay:ready_condition_delay",
        "//tests/integration/ready_conditions/file_state/exists:ready_condition_file",
        "//tests/integration/ready_conditions/file_state/not_existing:ready_condition_file_not_exists",
        "//tests/integration/rt_running_when_process_exits",
        "//tests/integration/run_target_requests/already_active_run_target",
        "//tests/integration/run_target_requests/forced_activation",
        "//tests/integration/run_target_requests/replaced_activation",
        "//tests/integration/run_target_requests/request_during_recovery/forced:forced_request_during_recovery",
        "//tests/integration/run_target_requests/request_during_recovery/non_forced:non_forced_request_during_recovery",
        "//tests/integration/run_target_requests/same_run_target_in_transition",
        "//tests/integration/run_target_requests/unknown_run_target",
        "//tests/integration/run_target_transition_timeout",
        "//tests/integration/sandbox_options/non_root:sandbox_options_non_root",
        "//tests/integration/sandbox_options/root:sandbox_options",
        "//tests/integration/shared_dependency_shutdown",
        "//tests/integration/shutdown_signal",
        "//tests/integration/signal_mask",
        "//tests/integration/smoke",
        "//tests/integration/stress_tests/health_monitor",
        "//tests/integration/stress_tests/launch_manager",
        "//tests/integration/switch_run_target",
    ],
)
