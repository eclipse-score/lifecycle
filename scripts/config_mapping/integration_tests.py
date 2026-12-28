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

import subprocess
import pytest
import shutil
import sys
import os
from pathlib import Path
import filecmp
from attribute_plugin import add_test_properties
from scripts.config_mapping.lifecycle_config import (
    SUCCESS,
    SCHEMA_VALIDATION_DEPENDENCY_ERROR,
    SCHEMA_VALIDATION_FAILURE,
    CUSTOM_VALIDATION_FAILURE,
)

script_dir = Path(__file__).parent
tests_dir = script_dir / "tests"
lifecycle_script = script_dir / "lifecycle_config.py"


def run(
    input_file: Path,
    test_name: str,
    schema_file: Path,
    compare_files_only=[],
    exclude_files=[],
    compare_output=True,
):
    """
    Execute the mapping script with the given input file and compare the generated output with the expected output.
    Input:
    - input_file: The path to the input JSON file for the mapping script
    - test_name: The name of the test case, which corresponds to a subdirectory in the "tests" directory containing the expected output
    """
    actual_output_dir = tests_dir / test_name / "actual_output"
    expected_output_dir = tests_dir / test_name / "expected_output"

    if compare_files_only and exclude_files:
        raise AssertionError(
            "You may only make use of either parameters: compare_files_only or exclude_files, but not both."
        )

    # Clean and create actual output directory
    if actual_output_dir.exists():
        shutil.rmtree(actual_output_dir)
    actual_output_dir.mkdir(parents=True)

    # Execute lifecycle_config.py
    cmd = [
        sys.executable,
        str(lifecycle_script),
        str(input_file),
        "-o",
        str(actual_output_dir),
        "--schema",
        str(schema_file),
    ]

    # Pass the parent process's sys.path so the subprocess can find packages
    # installed in the bazel virtualenv (e.g. jsonschema).
    env = os.environ.copy()
    env["PYTHONPATH"] = os.pathsep.join(sys.path)

    try:
        result = subprocess.run(
            cmd, check=True, capture_output=True, text=True, env=env
        )
        print(f"Command executed successfully: {' '.join(cmd)}")
        print(f"Output: {result.stdout}")
    except subprocess.CalledProcessError as e:
        print(f"Command failed: {' '.join(cmd)}")
        print(f"Error: {e.stderr}")
        raise

    if compare_output:
        if compare_files_only:
            # Compare only specific files
            if not compare_files(
                actual_output_dir, expected_output_dir, compare_files_only
            ):
                raise AssertionError(
                    "Actual output files do not match expected output files."
                )
        else:
            # Compare the complete directory content
            if not compare_directories(
                actual_output_dir, expected_output_dir, exclude_files
            ):
                raise AssertionError("Actual output does not match expected output.")
    return result


def compare_directories(dir1: Path, dir2: Path, exclude_files: list) -> bool:
    """
    Compare two directories recursively. Return True if they are the same, False otherwise.
    """
    dcmp = filecmp.dircmp(dir1, dir2, ignore=exclude_files)

    if dcmp.left_only or dcmp.right_only or dcmp.diff_files:
        print(f"Directories differ: {dir1} vs {dir2}")
        print(f"Only in {dir1}: {dcmp.left_only}")
        print(f"Only in {dir2}: {dcmp.right_only}")
        print(f"Different files: {dcmp.diff_files}")
        return False

    for common_dir in dcmp.common_dirs:
        if not compare_directories(dir1 / common_dir, dir2 / common_dir):
            return False

    return True


def compare_files(dir1: Path, dir2: Path, files: list) -> bool:
    """
    Compare specific files in two directories. Return True if they are the same, False otherwise.
    """
    for file in files:
        file1 = dir1 / file
        file2 = dir2 / file
        if not filecmp.cmp(file1, file2, shallow=False):
            print(f"Files differ: {file1} vs {file2}")
            return False
    return True


def test_smoke_test(schema_file):
    """
    Basic Smoketest for generating both launch manager and health monitoring configuration
    """

    test_name = "smoke_test"
    input_file = tests_dir / test_name / "input" / "lm_config.json"

    run(input_file, test_name, schema_file)


def test_minimal_config(schema_file):
    """
    Test generation of launch manager configuration
    with only minimal required fields (no defaults section, minimal components).
    """
    test_name = "minimal_config_test"
    input_file = tests_dir / test_name / "input" / "lm_config.json"

    run(input_file, test_name, schema_file)


@add_test_properties(
    partially_verifies=[
        "comp_req__launch_man__central_default_defines",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_full_config(schema_file):
    """
    Test generation of launch manager configuration
    with all parameters specified at every level (defaults, components, Run Targets,
    alive supervision, sandbox, etc.).
    """
    test_name = "full_config_test"
    input_file = tests_dir / test_name / "input" / "lm_config.json"

    run(input_file, test_name, schema_file)


def test_boundary_values(schema_file):
    """
    Test that the minimum and maximum values allowed by the schema are accepted
    and passed through to the generated configuration.
    """
    test_name = "boundary_values_test"
    input_file = tests_dir / test_name / "input" / "lm_config.json"

    run(input_file, test_name, schema_file)


# Define the parameterized test cases
CUSTOM_VALIDATION_TEST_CASES = [
    {
        "config_filename": "fallback_run_target.json",
        "expected_logs": [
            'recovery RunTarget must be set to "fallback_run_target"',
            'RunTarget name "fallback_run_target" is reserved',
        ],
        "test_id": "fallback_run_target_name",
    },
    {
        "config_filename": "reporting_and_terminated_ready_condition.json",
        "expected_logs": [
            "Error: Component 'reporting_and_kterminated': application_type = 'Reporting' only currently supports a 'Running' process state as a ready condition",
        ],
        "test_id": "reporting_terminated_condition",
    },
    {
        "config_filename": "delay_not_less_than_ready_timeout.json",
        "expected_logs": [
            "Error: Component 'delay_component': ready_condition delay_ms (500) must be less than ready_timeout_ms (500).",
        ],
        "test_id": "delay_not_less_than_ready_timeout",
    },
    {
        "config_filename": "cyclic_component_dependency.json",
        "expected_logs": [
            "Cyclic dependency detected",
        ],
        "test_id": "cyclic_component_dependency",
    },
    {
        "config_filename": "cyclic_run_target_dependency.json",
        "expected_logs": [
            "Cyclic dependency detected",
        ],
        "test_id": "cyclic_run_target_dependency",
    },
    {
        "config_filename": "unknown_component_dependency.json",
        "expected_logs": [
            "Component 'comp_a' depends on unknown component 'nonexistent'.",
        ],
        "test_id": "unknown_component_dependency",
    },
    {
        "config_filename": "unknown_run_target_dependency.json",
        "expected_logs": [
            "Run Target depends on unknown Run Target or component 'ghost_component'.",
        ],
        "test_id": "unknown_run_target_dependency",
    },
]


@add_test_properties(
    partially_verifies=[
        "comp_req__launch_man__comp_dep_ver_cmp_time",
        "feat_req__lifecycle__config_file_verification",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
@pytest.mark.parametrize(
    "config_filename, expected_logs",
    [
        (case["config_filename"], case["expected_logs"])
        for case in CUSTOM_VALIDATION_TEST_CASES
    ],
    ids=[case["test_id"] for case in CUSTOM_VALIDATION_TEST_CASES],
)
def test_custom_validation_failures(schema_file, config_filename, expected_logs):
    """Test that custom validation checks correctly reject invalid configurations."""
    test_name = "custom_validation_failures_test"
    input_file = tests_dir / test_name / "input" / config_filename
    try:
        run(input_file, test_name, schema_file)
        raise AssertionError(
            f"Expected validation failure for {config_filename}, but the mapping script executed successfully."
        )
    except subprocess.CalledProcessError as e:
        assert e.returncode == CUSTOM_VALIDATION_FAILURE, (
            f"Expected exit code {CUSTOM_VALIDATION_FAILURE}, got {e.returncode}"
        )
        actual_error_output = e.stderr
        for expected_log in expected_logs:
            assert expected_log in actual_error_output, (
                f"Expected error message not found: {expected_log}\n"
                f"Actual error output: {actual_error_output}"
            )


def test_custom_validation_warning_allows_generation(schema_file):
    """Test that a warning-only custom validation finding logs a warning but allows generation."""
    test_name = "custom_validation_failures_test"
    input_file = (
        tests_dir
        / test_name
        / "input"
        / "shutdown_timeout_and_terminated_ready_condition.json"
    )
    expected_warning = (
        "Warning: Component 'shutdown_timeout_and_kterminated': "
        "'shutdown_timeout_ms' has been configured with a Terminated ready condition. "
        "The configured 'shutdown_timeout_ms' will have no effect."
    )
    result = run(input_file, test_name, schema_file, compare_output=False)
    actual_output = result.stdout + "\n" + result.stderr
    assert expected_warning in actual_output, (
        f"Expected warning/message not found: {expected_warning}\n"
        f"Actual script output: {actual_output}"
    )


# Define the parameterized test cases
SCHEMA_VALIDATION_TEST_CASES = [
    {
        "config_filename": "lm_config.json",
        "test_id": "missing_recovery_action",
    },
    {
        "config_filename": "invalid_activation_attempts.json",
        "test_id": "invalid_activation_attempts",
    },
    {
        "config_filename": "zero_activation_attempts.json",
        "test_id": "zero_activation_attempts",
    },
    {
        "config_filename": "invalid_activation_retry_delay_ms.json",
        "test_id": "invalid_activation_retry_delay_ms",
    },
    {
        "config_filename": "negative_activation_retry_delay_ms.json",
        "test_id": "negative_activation_retry_delay_ms",
    },
    {
        "config_filename": "negative_scheduling_priority.json",
        "test_id": "negative_scheduling_priority",
    },
    {
        "config_filename": "invalid_scheduling_priority.json",
        "test_id": "invalid_scheduling_priority",
    },
    {
        "config_filename": "invalid_uid.json",
        "test_id": "invalid_uid",
    },
    {
        "config_filename": "invalid_gid.json",
        "test_id": "invalid_gid",
    },
    {
        "config_filename": "invalid_umask.json",
        "test_id": "invalid_umask",
    },
    {
        "config_filename": "invalid_supplementary_group_ids.json",
        "test_id": "invalid_supplementary_group_ids",
    },
    {
        "config_filename": "invalid_failed_cycles_tolerance.json",
        "test_id": "invalid_failed_cycles_tolerance",
    },
    {
        "config_filename": "invalid_min_indications.json",
        "test_id": "invalid_min_indications",
    },
    {
        "config_filename": "invalid_max_indications.json",
        "test_id": "invalid_max_indications",
    },
    {
        "config_filename": "invalid_bin_dir.json",
        "test_id": "invalid_bin_dir",
    },
    {
        "config_filename": "invalid_component_dependency.json",
        "test_id": "invalid_component_dependency",
    },
    {
        "config_filename": "invalid_run_target_dependency.json",
        "test_id": "invalid_run_target_dependency",
    },
    {
        "config_filename": "invalid_fallback_dependency.json",
        "test_id": "invalid_fallback_dependency",
    },
    {
        "config_filename": "invalid_initial_run_target.json",
        "test_id": "invalid_initial_run_target",
    },
    {
        "config_filename": "invalid_switch_run_target.json",
        "test_id": "invalid_switch_run_target",
    },
    {
        "config_filename": "invalid_restart_parameters.json",
        "test_id": "invalid_restart_parameters",
    },
    {
        "config_filename": "invalid_delay_ms.json",
        "test_id": "invalid_delay_ms",
    },
    {
        "config_filename": "zero_alive_evaluation_cycle_ms.json",
        "test_id": "zero_alive_evaluation_cycle_ms",
    },
    {
        "config_filename": "invalid_alive_evaluation_cycle_ms.json",
        "test_id": "invalid_alive_evaluation_cycle_ms",
    },
    {
        "config_filename": "too_few_worker_threads.json",
        "test_id": "too_few_worker_threads",
    },
    {
        "config_filename": "too_many_worker_threads.json",
        "test_id": "too_many_worker_threads",
    },
    {
        "config_filename": "missing_schema_version.json",
        "test_id": "missing_schema_version",
    },
    {
        "config_filename": "missing_launch_manager.json",
        "test_id": "missing_launch_manager",
    },
    {
        "config_filename": "missing_fallback_run_target.json",
        "test_id": "missing_fallback_run_target",
    },
]


@add_test_properties(
    partially_verifies=[
        "comp_req__launch_man__comp_dep_ver_cmp_time",
        "feat_req__lifecycle__config_file_verification",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
@pytest.mark.parametrize(
    "config_filename",
    [(case["config_filename"]) for case in SCHEMA_VALIDATION_TEST_CASES],
    ids=[case["test_id"] for case in SCHEMA_VALIDATION_TEST_CASES],
)
def test_schema_validation_failures(schema_file, config_filename):
    """
    Test that schema validation errors are correctly raised when the input
    configuration does not conform to the defined JSON schema (missing required
    fields, invalid types/patterns, and out-of-range values).
    """
    test_name = "schema_validation_failure_test"
    input_file = tests_dir / test_name / "input" / config_filename

    try:
        run(input_file, test_name, schema_file)
        raise AssertionError(
            "Expected an error due to schema validation failures, but the mapping script executed successfully."
        )
    except subprocess.CalledProcessError as e:
        assert e.returncode == SCHEMA_VALIDATION_FAILURE, (
            f"Expected exit code {SCHEMA_VALIDATION_FAILURE}, got {e.returncode}"
        )


def _run_lifecycle_script(
    input_file: Path, output_dir: Path, schema_file: Path
) -> subprocess.CompletedProcess:
    """Execute lifecycle_config.py without raising on non-zero exit code."""
    output_dir.mkdir(parents=True, exist_ok=True)
    cmd = [
        sys.executable,
        str(lifecycle_script),
        str(input_file),
        "-o",
        str(output_dir),
        "--schema",
        str(schema_file),
    ]
    env = os.environ.copy()
    env["PYTHONPATH"] = os.pathsep.join(sys.path)
    return subprocess.run(cmd, check=False, capture_output=True, text=True, env=env)


@add_test_properties(
    partially_verifies=[
        "comp_req__launch_man__comp_dep_ver_cmp_time",
        "feat_req__lifecycle__config_file_verification",
    ],
    test_type="requirements-based",
    derivation_technique="error-guessing",
)
def test_malformed_json_fails(schema_file, tmp_path):
    """Test that syntactically invalid JSON fails with a non-zero exit code and produces no output."""
    malformed_file = tmp_path / "malformed.json"
    malformed_file.write_text('{"schema_version": 4,', encoding="utf-8")
    out_dir = tmp_path / "out"

    result = _run_lifecycle_script(malformed_file, out_dir, Path(schema_file))
    assert result.returncode != SUCCESS, (
        "Expected non-zero exit code for malformed JSON input."
    )
    assert "JSONDecodeError" in result.stderr
    assert not any(out_dir.iterdir())


@add_test_properties(
    partially_verifies=[
        "comp_req__launch_man__comp_dep_ver_cmp_time",
        "feat_req__lifecycle__config_file_verification",
    ],
    test_type="requirements-based",
    derivation_technique="error-guessing",
)
def test_missing_config_file_fails(schema_file, tmp_path):
    """Test that a missing input configuration file fails with a non-zero exit code and produces no output."""
    missing_file = tmp_path / "does_not_exist.json"
    out_dir = tmp_path / "out"

    result = _run_lifecycle_script(missing_file, out_dir, Path(schema_file))
    assert result.returncode != SUCCESS, (
        "Expected non-zero exit code for missing configuration file."
    )
    assert "FileNotFoundError" in result.stderr
    assert not any(out_dir.iterdir())


@add_test_properties(
    fully_verifies=[
        "comp_req__launch_man__comp_dep_ver_cmp_time",
    ],
    partially_verifies=[
        "feat_req__lifecycle__config_file_verification",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_invalid_config_rejected_at_compile_time(schema_file, tmp_path):
    """
    Verify end-to-end that lifecycle_config.py (via the exact CLI invoked by
    launch_manager_config in config.bzl) rejects every category of invalid
    configuration with a non-zero exit code and produces no output files:
    malformed JSON, missing file, missing required schema fields, invalid
    schema values, custom semantic errors, and cyclic/unknown component and
    Run Target dependencies.
    """
    malformed_file = tmp_path / "malformed.json"
    malformed_file.write_text('{"schema_version": 4,', encoding="utf-8")
    missing_file = tmp_path / "does_not_exist.json"

    schema_failures = tests_dir / "schema_validation_failure_test" / "input"
    custom_failures = tests_dir / "custom_validation_failures_test" / "input"

    cases = [
        ("malformed_json", malformed_file, None),
        ("missing_file", missing_file, None),
        (
            "missing_schema_version",
            schema_failures / "missing_schema_version.json",
            SCHEMA_VALIDATION_FAILURE,
        ),
        (
            "missing_launch_manager",
            schema_failures / "missing_launch_manager.json",
            SCHEMA_VALIDATION_FAILURE,
        ),
        (
            "missing_fallback_run_target",
            schema_failures / "missing_fallback_run_target.json",
            SCHEMA_VALIDATION_FAILURE,
        ),
        (
            "missing_initial_run_target",
            schema_failures / "lm_config.json",
            SCHEMA_VALIDATION_FAILURE,
        ),
        (
            "invalid_schema_value",
            schema_failures / "invalid_initial_run_target.json",
            SCHEMA_VALIDATION_FAILURE,
        ),
        (
            "custom_validation_failure",
            custom_failures / "fallback_run_target.json",
            CUSTOM_VALIDATION_FAILURE,
        ),
        (
            "cyclic_component_dependency",
            custom_failures / "cyclic_component_dependency.json",
            CUSTOM_VALIDATION_FAILURE,
        ),
        (
            "cyclic_run_target_dependency",
            custom_failures / "cyclic_run_target_dependency.json",
            CUSTOM_VALIDATION_FAILURE,
        ),
        (
            "unknown_component_dependency",
            custom_failures / "unknown_component_dependency.json",
            CUSTOM_VALIDATION_FAILURE,
        ),
        (
            "unknown_run_target_dependency",
            custom_failures / "unknown_run_target_dependency.json",
            CUSTOM_VALIDATION_FAILURE,
        ),
    ]

    for case_name, input_file, expected_rc in cases:
        out_dir = tmp_path / case_name
        result = _run_lifecycle_script(input_file, out_dir, Path(schema_file))
        if expected_rc is None:
            assert result.returncode != SUCCESS, (
                f"{case_name}: expected non-zero exit code, got {result.returncode}"
            )
        else:
            assert result.returncode == expected_rc, (
                f"{case_name}: expected exit code {expected_rc}, got {result.returncode}\n"
                f"stderr: {result.stderr}"
            )
        assert not any(out_dir.iterdir()), (
            f"{case_name}: expected no output files on failure"
        )
