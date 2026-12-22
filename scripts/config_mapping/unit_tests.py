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

import json
import sys
import tempfile
from pathlib import Path

import pytest
from attribute_plugin import add_test_properties

# Ensure lifecycle_config.py can be found regardless of how Bazel lays out runfiles
_scripts_dir = Path(__file__).resolve().parent
if str(_scripts_dir) not in sys.path:
    sys.path.insert(0, str(_scripts_dir))

from lifecycle_config import (
    custom_validations,
    check_cyclic_dependencies,
    gen_config,
    get_working_dir,
    is_supervised,
    load_json_file,
    output_filename,
    parse_affinity_mask,
    preprocess_defaults,
    schema_validation,
    score_defaults,
    SCHED_POLICY_MAP,
    RLIMIT_UNLIMITED_SENTINEL,
)

# ---------------------------------------------------------------------------
# preprocess_defaults
# ---------------------------------------------------------------------------


def test_preprocessing_basic():
    """
    Basic smoketest for the preprocess_defaults function, to ensure that defaults are being applied and overridden correctly.
    """

    global_defaults = json.loads("""
    {
        "deployment_config": {
            "ready_timeout_ms": 500,
            "shutdown_timeout_ms": 500,
            "environmental_variables" : {
                "global_default1": "global_default_value1",
                "global_default2": "global_default_value2"
            },
            "sandbox": {
                "uid": 0,
                "supplementary_group_ids": [100]
            }
        },
        "component_properties": {
            "application_profile": {
                "application_type": "REPORTING",
                "is_self_terminating": false
            }
        },
        "launch_manager": {
            "alive_evaluation_cycle_ms": 500
        }
    }""")

    config = json.loads("""{
        "schema_version": 4,
        "defaults": {
            "deployment_config": {
                "shutdown_timeout_ms": 1000,
                "environmental_variables" : {
                    "global_default2": "config_default_overwritten_value2",
                    "config_default3": "config_default_value3",
                    "config_default4": "config_default_value4"
                },
                "recovery_action": {
                    "restart": {}
                }
            },
            "component_properties": {

            }
        },
        "components": {
            "test_comp": {
                "description": "Test component",
                "component_properties": {

                },
                "deployment_config": {
                    "environmental_variables": {
                        "config_default3": "config_overwritten_value3"
                    },
                    "sandbox": {
                        "uid": 0,
                        "gid": 1,
                        "supplementary_group_ids": [101]
                    },
                    "recovery_action": {
                        "switch_run_target": {
                            "run_target": "Off"
                        }
                    }
                }
            }
        },
        "run_targets": {},
        "launch_manager": {
            "alive_evaluation_cycle_ms": 100
        }
    }""")

    preprocessed_config = preprocess_defaults(global_defaults, config)

    expected_config = json.loads("""{
        "schema_version": 4,
        "components": {
            "test_comp": {
                "description": "Test component",
                "component_properties": {
                    "application_profile": {
                        "application_type": "REPORTING",
                        "is_self_terminating": false
                    }
                },
                "deployment_config": {
                    "ready_timeout_ms": 500,
                    "shutdown_timeout_ms": 1000,
                    "environmental_variables" : {
                        "global_default1": "global_default_value1",
                        "global_default2": "config_default_overwritten_value2",
                        "config_default3": "config_overwritten_value3",
                        "config_default4": "config_default_value4"
                    },
                    "sandbox": {
                        "uid": 0,
                        "gid":1,
                        "supplementary_group_ids": [101]
                    },
                    "recovery_action": {
                        "switch_run_target": {
                            "run_target": "Off"
                        }
                    }
                }
            }
        },
        "run_targets": {},
        "launch_manager": {
            "alive_evaluation_cycle_ms": 100
        }
    }""")

    assert preprocessed_config == expected_config, (
        "Preprocessed config does not match expected config."
    )


def test_preprocessing_non_merging_dicts():
    """
    Keys like 'recovery_action' must NOT merge defaults with user values --
    the user value should completely replace the default.
    """
    config = {
        "schema_version": 4,
        "defaults": {
            "deployment_config": {
                "recovery_action": {"restart": {}},
            }
        },
        "components": {
            "c1": {
                "component_properties": {},
                "deployment_config": {
                    "recovery_action": {
                        "switch_run_target": {"run_target": "fallback_run_target"}
                    },
                },
            },
            "c2": {"component_properties": {}, "deployment_config": {}},
        },
    }
    result = preprocess_defaults(score_defaults, config)
    assert result["components"]["c1"]["deployment_config"]["recovery_action"] == {
        "switch_run_target": {"run_target": "fallback_run_target"}
    }
    # The config default restart replaces the score default switch_run_target
    assert result["components"]["c2"]["deployment_config"]["recovery_action"] == {
        "restart": {}
    }


def test_preprocessing_overrides_lists():
    """
    Lists in component_properties should be completely replaced by user values,
    not concatenated with default lists.
    """
    config = {
        "schema_version": 4,
        "defaults": {
            "component_properties": {
                "depends_on": ["default_dep1", "default_dep2"],
            }
        },
        "components": {
            "c1": {
                "component_properties": {
                    "depends_on": ["user_dep"],
                }
            }
        },
    }
    result = preprocess_defaults(score_defaults, config)
    assert result["components"]["c1"]["component_properties"]["depends_on"] == [
        "user_dep"
    ]


def test_preprocessing_minimal_config():
    """
    A config with only components and minimal keys should still work -- defaults applied.
    """
    config = {
        "schema_version": 4,
        "components": {
            "c1": {
                "component_properties": {
                    "application_profile": {"application_type": "REPORTING"}
                }
            }
        },
        "run_targets": {"Startup": {"transition_timeout_ms": 1}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {"transition_timeout_ms": 2},
        },
    }
    result = preprocess_defaults(score_defaults, config)
    assert (
        result["components"]["c1"]["deployment_config"]["ready_timeout_ms"] == 500
    )  # from global defaults
    assert result["run_targets"]["Startup"]["transition_timeout_ms"] == 1  # user value
    assert "fallback_run_target" in result["launch_manager"]
    assert result["launch_manager"]["fallback_run_target"]["transition_timeout_ms"] == 2


def test_preprocessing_empty_components():
    """
    With no components defined the output should still have all top-level sections.
    """
    config = {
        "schema_version": 4,
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {"transition_timeout_ms": 1},
        },
    }
    result = preprocess_defaults(score_defaults, config)
    assert result["components"] == {}
    assert "Startup" in result["run_targets"]


def test_preprocessing_fallback_with_custom_defaults():
    """
    fallback_run_target should use transition_timeout_ms from merged defaults (config-level)
    rather than from score_defaults.
    """
    config = {
        "schema_version": 4,
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {},
        },
        "defaults": {"run_target": {"transition_timeout_ms": 99}},
    }
    result = preprocess_defaults(score_defaults, config)
    assert (
        result["launch_manager"]["fallback_run_target"]["transition_timeout_ms"] == 99
    )


def test_preprocessing_alive_evaluation_cycle_ms():
    """
    launch_manager.alive_evaluation_cycle_ms falls back to the score default when not set,
    and the configured value is kept when set.
    """
    config = {
        "schema_version": 4,
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {},
        },
    }
    result = preprocess_defaults(score_defaults, config)
    assert result["launch_manager"]["alive_evaluation_cycle_ms"] == 500

    config["launch_manager"]["alive_evaluation_cycle_ms"] = 250
    result = preprocess_defaults(score_defaults, config)
    assert result["launch_manager"]["alive_evaluation_cycle_ms"] == 250


def test_preprocessing_worker_threads():
    """
    launch_manager.worker_threads falls back to the score default when not set,
    and the configured value is kept when set.
    """
    config = {
        "schema_version": 4,
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {},
        },
    }
    result = preprocess_defaults(score_defaults, config)
    assert result["launch_manager"]["worker_threads"] == 16

    config["launch_manager"]["worker_threads"] = 8
    result = preprocess_defaults(score_defaults, config)
    assert result["launch_manager"]["worker_threads"] == 8


def test_preprocessing_alive_supervision_presence_based_on_app_type():
    """
    Supervised application types (Reporting_And_Supervised, State_Manager)
    must have alive_supervision in component_properties.application_profile.
    Non-supervised types (Native, Reporting) must not.
    """
    config = {
        "schema_version": 4,
        "components": {
            "native_app": {
                "component_properties": {
                    "application_profile": {"application_type": "Native"}
                }
            },
            "reporting_app": {
                "component_properties": {
                    "application_profile": {"application_type": "Reporting"}
                }
            },
            "supervised_app": {
                "component_properties": {
                    "application_profile": {
                        "application_type": "Reporting_And_Supervised"
                    }
                }
            },
            "sm_app": {
                "component_properties": {
                    "application_profile": {"application_type": "State_Manager"}
                }
            },
        },
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {},
        },
    }
    result = preprocess_defaults(score_defaults, config)
    cp = result["components"]
    assert (
        "alive_supervision"
        not in cp["native_app"]["component_properties"]["application_profile"]
    )
    assert (
        "alive_supervision"
        not in cp["reporting_app"]["component_properties"]["application_profile"]
    )
    assert (
        "alive_supervision"
        in cp["supervised_app"]["component_properties"]["application_profile"]
    )
    assert (
        "alive_supervision"
        in cp["sm_app"]["component_properties"]["application_profile"]
    )


def _minimal_config_with_component(component):
    return {
        "schema_version": 4,
        "components": {"c1": component},
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {},
        },
    }


@pytest.mark.parametrize(
    "component",
    [
        pytest.param({}, id="no_component_properties"),
        pytest.param({"component_properties": {}}, id="empty_component_properties"),
        pytest.param(
            {"component_properties": {"application_profile": {}}},
            id="empty_application_profile",
        ),
        pytest.param(
            {
                "component_properties": {
                    "application_profile": {"is_self_terminating": False}
                }
            },
            id="application_profile_without_application_type",
        ),
    ],
)
def test_preprocessing_application_type_defaults_to_reporting_and_supervised(
    component,
):
    """
    If application_type is not configured, the S-CORE standard default
    'Reporting_And_Supervised' must be applied, including alive_supervision.
    """
    result = preprocess_defaults(
        score_defaults, _minimal_config_with_component(component)
    )
    profile = result["components"]["c1"]["component_properties"]["application_profile"]
    assert profile["application_type"] == "Reporting_And_Supervised"
    assert "alive_supervision" in profile
    assert is_supervised(profile["application_type"])


def test_preprocessing_preserves_component_description():
    """
    Component descriptions from the input should be preserved in the output.
    """
    config = {
        "schema_version": 4,
        "components": {
            "my_app": {
                "description": "My application desc",
                "component_properties": {},
            },
        },
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {},
        },
    }
    result = preprocess_defaults(score_defaults, config)
    assert result["components"]["my_app"]["description"] == "My application desc"


def test_preprocessing_env_vars_deep_merge():
    """
    Environmental variables should be deep-merged across all levels:
    global_defaults -> config_defaults -> component_deployment_config.
    """
    merged_defaults = score_defaults.copy()
    merged_defaults["deployment_config"] = {
        **score_defaults["deployment_config"],
        "environmental_variables": {"GLOBAL_VAR": "from_global"},
    }

    config = {
        "schema_version": 4,
        "defaults": {
            "deployment_config": {
                "environmental_variables": {"DEFAULT_VAR": "from_defaults"}
            }
        },
        "components": {
            "c1": {
                "component_properties": {},
                "deployment_config": {
                    "environmental_variables": {"COMP_VAR": "from_component"}
                },
            }
        },
    }
    result = preprocess_defaults(merged_defaults, config)
    env = result["components"]["c1"]["deployment_config"]["environmental_variables"]
    assert "COMP_VAR" in env
    assert env["COMP_VAR"] == "from_component"
    assert "DEFAULT_VAR" in env
    assert env["DEFAULT_VAR"] == "from_defaults"
    assert "GLOBAL_VAR" in env
    assert env["GLOBAL_VAR"] == "from_global"


def test_preprocessing_no_defaults_section():
    """
    When no 'defaults' section in config, score_defaults are applied directly.
    """
    config = {
        "schema_version": 4,
        "components": {
            "c1": {
                "component_properties": {
                    "application_profile": {"application_type": "REPORTING"}
                },
            }
        },
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {"transition_timeout_ms": 1},
        },
    }
    result = preprocess_defaults(score_defaults, config)
    # ready_timeout_ms comes from score_defaults
    assert result["components"]["c1"]["deployment_config"]["ready_timeout_ms"] == 500
    # bin_dir comes from score_defaults
    assert result["components"]["c1"]["deployment_config"]["bin_dir"] == "/opt"


def _config_with_file_state(file_state):
    return {
        "schema_version": 4,
        "components": {
            "c1": {
                "component_properties": {
                    "binary_name": "c1",
                    "ready_condition": {"file_state": file_state},
                }
            }
        },
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {"transition_timeout_ms": 1},
        },
    }


def test_preprocessing_file_state_defaults():
    """
    A file_state ready condition only requires a file_path, state and
    polling_interval_ms are filled in with their defaults.
    """
    config = _config_with_file_state({"file_path": "/tmp/ready"})
    result = preprocess_defaults(score_defaults, config)
    ready_condition = result["components"]["c1"]["component_properties"][
        "ready_condition"
    ]
    assert ready_condition == {
        "file_state": {
            "file_path": "/tmp/ready",
            "state": "Exists",
            "polling_interval_ms": 10,
        }
    }


def test_preprocessing_file_state_defaults_overridden():
    """
    User specified file_state values take precedence over the defaults.
    """
    config = _config_with_file_state(
        {"file_path": "/tmp/ready", "state": "NotExisting", "polling_interval_ms": 500}
    )
    result = preprocess_defaults(score_defaults, config)
    file_state = result["components"]["c1"]["component_properties"]["ready_condition"][
        "file_state"
    ]
    assert file_state["state"] == "NotExisting"
    assert file_state["polling_interval_ms"] == 500


def test_preprocessing_file_state_defaults_not_applied_for_process_state():
    """
    Without a file_state ready condition, no file_state defaults are added.
    """
    config = {
        "schema_version": 4,
        "components": {
            "c1": {
                "component_properties": {
                    "binary_name": "c1",
                    "ready_condition": {"process_state": "Terminated"},
                }
            }
        },
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {"transition_timeout_ms": 1},
        },
    }
    result = preprocess_defaults(score_defaults, config)
    assert result["components"]["c1"]["component_properties"]["ready_condition"] == {
        "process_state": "Terminated"
    }


# ---------------------------------------------------------------------------
# check_cyclic_dependencies
# ---------------------------------------------------------------------------


def test_cyclic_dependencies_no_cycle():
    """No dependency cycles -- should not raise."""
    config = {
        "schema_version": 4,
        "components": {
            "a": {"component_properties": {"depends_on": []}},
            "b": {"component_properties": {"depends_on": ["a"]}},
        },
        "run_targets": {"Startup": {"depends_on": ["b"]}},
        "launch_manager": {"fallback_run_target": {}},
    }
    check_cyclic_dependencies(config)  # no exception == pass


@add_test_properties(
    partially_verifies=[
        "comp_req__launch_man__comp_dep_ver_cmp_time",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_cyclic_dependencies_direct_component_cycle():
    """A -> B -> A in component dependencies should raise (when reachable from a Run Target)."""
    config = {
        "schema_version": 4,
        "components": {
            "a": {"component_properties": {"depends_on": ["b"]}},
            "b": {"component_properties": {"depends_on": ["a"]}},
        },
        "run_targets": {"Startup": {"depends_on": ["a"]}},
        "launch_manager": {"fallback_run_target": {}},
    }
    with pytest.raises(ValueError, match="Cyclic dependency"):
        check_cyclic_dependencies(config)


@add_test_properties(
    partially_verifies=[
        "comp_req__launch_man__comp_dep_ver_cmp_time",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_cyclic_dependencies_indirect_component_cycle():
    """A -> B -> C -> A in component dependencies should raise (when reachable)."""
    config = {
        "schema_version": 4,
        "components": {
            "a": {"component_properties": {"depends_on": ["b"]}},
            "b": {"component_properties": {"depends_on": ["c"]}},
            "c": {"component_properties": {"depends_on": ["a"]}},
        },
        "run_targets": {"Startup": {"depends_on": ["a"]}},
        "launch_manager": {"fallback_run_target": {}},
    }
    with pytest.raises(ValueError, match="Cyclic dependency"):
        check_cyclic_dependencies(config)


@add_test_properties(
    partially_verifies=[
        "comp_req__launch_man__comp_dep_ver_cmp_time",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_cyclic_dependencies_run_target_cycle():
    """Run Target depending on another that depends back should raise."""
    config = {
        "schema_version": 4,
        "components": {},
        "run_targets": {"RT1": {"depends_on": ["RT2"]}, "RT2": {"depends_on": ["RT1"]}},
        "launch_manager": {"fallback_run_target": {}},
    }
    with pytest.raises(ValueError, match="Cyclic dependency"):
        check_cyclic_dependencies(config)


def test_cyclic_dependencies_diamond_no_false_positive():
    """Diamond dependency (A->B, A->C, B->D, C->D) should not raise."""
    config = {
        "schema_version": 4,
        "components": {
            "a": {"component_properties": {"depends_on": ["b", "c"]}},
            "b": {"component_properties": {"depends_on": ["d"]}},
            "c": {"component_properties": {"depends_on": ["d"]}},
            "d": {"component_properties": {"depends_on": []}},
        },
        "run_targets": {"Startup": {"depends_on": ["a"]}},
        "launch_manager": {"fallback_run_target": {}},
    }
    check_cyclic_dependencies(config)  # no exception == pass


@add_test_properties(
    partially_verifies=[
        "comp_req__launch_man__comp_dep_ver_cmp_time",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_cyclic_dependencies_component_depends_on_nonexistent():
    """Component depending on something not in components or run_targets should raise."""
    config = {
        "schema_version": 4,
        "components": {"a": {"component_properties": {"depends_on": ["nonexistent"]}}},
        "run_targets": {"RT1": {"depends_on": ["a"]}},
        "launch_manager": {"fallback_run_target": {}},
    }
    with pytest.raises(ValueError):
        check_cyclic_dependencies(config)


@add_test_properties(
    partially_verifies=[
        "comp_req__launch_man__comp_dep_ver_cmp_time",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_cyclic_dependencies_run_target_depends_on_unknown():
    """Run Target depending on unknown target/component should raise."""
    config = {
        "schema_version": 4,
        "components": {},
        "run_targets": {"RT1": {"depends_on": ["ghost_component"]}},
        "launch_manager": {"fallback_run_target": {}},
    }
    with pytest.raises(ValueError, match="unknown"):
        check_cyclic_dependencies(config)


@add_test_properties(
    partially_verifies=[
        "comp_req__launch_man__comp_dep_ver_cmp_time",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_cyclic_dependencies_self_referencing_component():
    """A component depending on itself should raise."""
    config = {
        "schema_version": 4,
        "components": {"a": {"component_properties": {"depends_on": ["a"]}}},
        "run_targets": {"Startup": {"depends_on": ["a"]}},
        "launch_manager": {"fallback_run_target": {}},
    }
    with pytest.raises(ValueError, match="Cyclic dependency"):
        check_cyclic_dependencies(config)


def test_cyclic_dependencies_unreachable_components_ignored():
    """Components not reachable from any Run Target or fallback should not be checked."""
    config = {
        "schema_version": 4,
        "components": {
            "orphan_a": {"component_properties": {"depends_on": ["orphan_b"]}},
            "orphan_b": {"component_properties": {"depends_on": ["orphan_a"]}},
            "reachable": {"component_properties": {"depends_on": []}},
        },
        "run_targets": {"Startup": {"depends_on": ["reachable"]}},
        "launch_manager": {"fallback_run_target": {}},
    }
    check_cyclic_dependencies(config)  # no exception -- orphans are not reachable


# ---------------------------------------------------------------------------
# custom_validations
# ---------------------------------------------------------------------------


@pytest.fixture()
def full_valid_config():
    """Return a preprocessed config that passes all custom validations."""
    return {
        "schema_version": 4,
        "components": {
            "app1": {
                "component_properties": {
                    "application_profile": {"application_type": "REPORTING"},
                    "ready_condition": {"process_state": "Running"},
                }
            }
        },
        "run_targets": {"Startup": {"depends_on": []}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {},
        },
    }


def test_custom_validations_passes_valid_config(full_valid_config):
    """A fully valid config should return True."""
    assert custom_validations(full_valid_config) is True


def test_custom_validations_initial_run_target_other_than_startup(full_valid_config):
    """Any RunTarget may be used as initial_run_target, not only 'Startup'."""
    full_valid_config["run_targets"] = {"Running": {"depends_on": []}}
    full_valid_config["launch_manager"]["initial_run_target"] = "Running"
    assert custom_validations(full_valid_config) is True


def test_custom_validations_no_startup_run_target(full_valid_config):
    """'Startup' is no longer a mandatory RunTarget."""
    del full_valid_config["run_targets"]["Startup"]
    full_valid_config["run_targets"]["Boot"] = {"depends_on": []}
    full_valid_config["launch_manager"]["initial_run_target"] = "Boot"
    assert custom_validations(full_valid_config) is True


def test_custom_validations_fallback_as_run_target_name(full_valid_config):
    """RunTarget name 'fallback_run_target' is reserved."""
    full_valid_config["run_targets"]["fallback_run_target"] = {}
    assert custom_validations(full_valid_config) is False


def test_custom_validations_component_and_run_target_same_name(full_valid_config):
    """A name may not be used for both a Component and a RunTarget."""
    full_valid_config["run_targets"]["app1"] = {"depends_on": []}
    assert custom_validations(full_valid_config) is False


def test_custom_validations_recovery_target_not_fallback(full_valid_config):
    """Recovery actions must switch to fallback_run_target (currently a known limitation)."""
    full_valid_config["run_targets"]["Running"] = {
        "recovery_action": {"switch_run_target": {"run_target": "SomeOtherRT"}}
    }
    assert custom_validations(full_valid_config) is False


def test_custom_validations_component_recovery_target_not_fallback(full_valid_config):
    """Component switch_run_target recovery actions must target fallback_run_target (currently a known limitation)."""
    full_valid_config["components"]["app1"]["deployment_config"] = {
        "recovery_action": {"switch_run_target": {"run_target": "Startup"}}
    }
    assert custom_validations(full_valid_config) is False


def test_custom_validations_component_recovery_target_fallback(full_valid_config):
    """A component switch_run_target recovery action targeting fallback_run_target is valid."""
    full_valid_config["components"]["app1"]["deployment_config"] = {
        "recovery_action": {"switch_run_target": {"run_target": "fallback_run_target"}}
    }
    assert custom_validations(full_valid_config) is True


def test_custom_validations_component_restart_recovery_action(full_valid_config):
    """A component restart recovery action is not affected by the fallback_run_target constraint."""
    full_valid_config["components"]["app1"]["deployment_config"] = {
        "recovery_action": {"restart": {}}
    }
    assert custom_validations(full_valid_config) is True


def test_custom_validations_ready_condition_file_state(full_valid_config):
    """A ready condition based on the file state alone is valid."""
    full_valid_config["components"]["app1"]["component_properties"][
        "ready_condition"
    ] = {"file_state": {"file_path": "/tmp/ready"}}
    assert custom_validations(full_valid_config) is True


def test_custom_validations_ready_condition_both_states(full_valid_config):
    """process_state and file_state must not be configured at the same time."""
    full_valid_config["components"]["app1"]["component_properties"][
        "ready_condition"
    ] = {
        "process_state": "Running",
        "file_state": {"file_path": "/tmp/ready"},
    }
    assert custom_validations(full_valid_config) is False


def test_custom_validations_ready_condition_delay(full_valid_config):
    """A delay ready condition which is less than the ready timeout is valid."""
    app1 = full_valid_config["components"]["app1"]
    app1["component_properties"]["ready_condition"] = {"delay_ms": 499}
    app1["deployment_config"] = {"ready_timeout_ms": 500}
    assert custom_validations(full_valid_config) is True


def test_custom_validations_ready_condition_delay_and_process_state(full_valid_config):
    """delay_ms and process_state must not be configured at the same time."""
    full_valid_config["components"]["app1"]["component_properties"][
        "ready_condition"
    ] = {"process_state": "Running", "delay_ms": 100}
    assert custom_validations(full_valid_config) is False


def test_custom_validations_ready_condition_delay_not_less_than_ready_timeout(
    full_valid_config,
):
    """A delay which is not less than the ready timeout is rejected."""
    app1 = full_valid_config["components"]["app1"]
    app1["component_properties"]["ready_condition"] = {"delay_ms": 500}
    app1["deployment_config"] = {"ready_timeout_ms": 500}
    assert custom_validations(full_valid_config) is False


@add_test_properties(
    partially_verifies=[
        "comp_req__launch_man__comp_dep_ver_cmp_time",
    ],
    test_type="requirements-based",
    derivation_technique="requirements-analysis",
)
def test_custom_validations_cyclic_deps_fails(full_valid_config):
    """Cyclic dependencies from check_cyclic_dependencies should be caught."""
    full_valid_config["components"]["c1"] = {
        "component_properties": {"depends_on": ["app1"]},
    }
    full_valid_config["components"]["app1"]["component_properties"]["depends_on"] = [
        "c1"
    ]
    full_valid_config["run_targets"]["Startup"]["depends_on"] = ["c1"]
    assert custom_validations(full_valid_config) is False


def test_custom_validations_multiple_errors(full_valid_config):
    """When multiple validations fail all errors are reported and result is False."""
    full_valid_config["run_targets"]["fallback_run_target"] = {"depends_on": []}
    full_valid_config["run_targets"]["app1"] = {"depends_on": []}
    assert custom_validations(full_valid_config) is False


# ---------------------------------------------------------------------------
# gen_config
# ---------------------------------------------------------------------------


def test_gen_config_minimal(tmp_path):
    """gen_config should produce a valid output file with minimal configuration."""
    config = {
        "schema_version": 4,
        "components": {
            "app1": {
                "component_properties": {
                    "application_profile": {"application_type": "REPORTING"}
                },
                "deployment_config": {
                    "ready_timeout_ms": 1000,
                    "shutdown_timeout_ms": 2000,
                    "bin_dir": "/opt/app",
                    "sandbox": {"uid": 1000, "gid": 1000},
                },
            }
        },
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {},
        },
    }
    gen_config(str(tmp_path), config, "test_input.json")
    output_files = list(tmp_path.glob("*.json"))
    assert len(output_files) == 1

    with open(output_files[0]) as f:
        output = json.load(f)

    assert output["schema_version"] == 4
    assert len(output["components"]) == 1
    assert output["components"][0]["name"] == "app1"
    assert output["initial_run_target"] == "Startup"
    assert "fallback_run_target" in output


def test_gen_config_delay_ready_condition(tmp_path):
    """gen_config should map delay_ms to a delay ready condition."""
    config = {
        "schema_version": 4,
        "components": {
            "app1": {
                "component_properties": {
                    "application_profile": {"application_type": "Native"},
                    "ready_condition": {"delay_ms": 500},
                },
                "deployment_config": {
                    "ready_timeout_ms": 1000,
                    "shutdown_timeout_ms": 2000,
                    "bin_dir": "/opt/app",
                    "sandbox": {"uid": 1000, "gid": 1000},
                },
            }
        },
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {},
        },
    }
    gen_config(str(tmp_path), config, "test_input.json")

    with open(tmp_path / "test_input_gen.json") as f:
        output = json.load(f)

    assert output["components"][0]["component_properties"]["ready_condition"] == {
        "delay": {"delay_ms": 500}
    }


def _gen_component_properties(tmp_path, component_properties):
    """Helper: run gen_config for a single component with the given component_properties, and
    return the generated component_properties."""
    config = {
        "schema_version": 4,
        "components": {
            "app1": {
                "component_properties": component_properties,
                "deployment_config": {
                    "ready_timeout_ms": 1000,
                    "shutdown_timeout_ms": 2000,
                    "bin_dir": "/opt",
                    "sandbox": {"uid": 1000, "gid": 1000},
                },
            }
        },
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {},
        },
    }
    gen_config(str(tmp_path), config, "test_input.json")
    with open(tmp_path / "test_input_gen.json") as f:
        return json.load(f)["components"][0]["component_properties"]


_FILE_STATE = {"file_path": "/tmp/ready", "state": "Exists", "polling_interval_ms": 10}


@pytest.mark.parametrize(
    "application_type, ready_condition, expected, warns",
    [
        ("Native", None, {"process_started": {}}, False),
        ("Native", {"process_state": "Running"}, {"process_started": {}}, False),
        ("Reporting", None, {"running_reported": {}}, False),
        ("Reporting", {"process_state": "Running"}, {"running_reported": {}}, False),
        (
            "Reporting_And_Supervised",
            {"process_state": "Running"},
            {"running_reported": {}},
            False,
        ),
        (
            "State_Manager",
            {"process_state": "Running"},
            {"running_reported": {}},
            False,
        ),
        ("Native", {"process_state": "Terminated"}, {"process_exited": {}}, False),
        ("Reporting", {"process_state": "Terminated"}, {"process_exited": {}}, True),
        ("Native", {"file_state": _FILE_STATE}, {"file_state": _FILE_STATE}, False),
        ("Reporting", {"file_state": _FILE_STATE}, {"file_state": _FILE_STATE}, True),
        ("Native", {"delay_ms": 500}, {"delay": {"delay_ms": 500}}, False),
        ("Reporting", {"delay_ms": 500}, {"delay": {"delay_ms": 500}}, True),
    ],
)
def test_gen_config_maps_ready_condition(
    tmp_path, capsys, application_type, ready_condition, expected, warns
):
    """
    gen_config maps the legacy ready condition to exactly one ready condition, depending on the
    application type. A reporting application no longer waits for kRunning first before
    Terminated, file_state or delay_ms, which is reported as a warning.
    """
    component_properties = {
        "application_profile": {
            "application_type": application_type,
            "alive_supervision": {
                "reporting_cycle_ms": 1000,
                "failed_cycles_tolerance": 3,
                "min_indications": 1,
                "max_indications": 5,
            },
        }
    }
    if ready_condition is not None:
        component_properties["ready_condition"] = ready_condition

    props = _gen_component_properties(tmp_path, component_properties)

    assert props["ready_condition"] == expected
    assert ("no longer waits for kRunning" in capsys.readouterr().err) == warns


def test_gen_config_drops_application_profile(tmp_path):
    """The generated config has no application_profile."""
    props = _gen_component_properties(
        tmp_path, {"application_profile": {"application_type": "Native"}}
    )
    assert "application_profile" not in props


def test_gen_config_state_manager_has_role(tmp_path):
    """Only the application type State_Manager is mapped to the role StateManager."""
    alive_supervision = {
        "reporting_cycle_ms": 1000,
        "failed_cycles_tolerance": 3,
        "min_indications": 1,
        "max_indications": 5,
    }
    props = _gen_component_properties(
        tmp_path,
        {
            "application_profile": {
                "application_type": "State_Manager",
                "alive_supervision": alive_supervision,
            }
        },
    )
    assert props["role"] == "StateManager"

    props = _gen_component_properties(
        tmp_path,
        {
            "application_profile": {
                "application_type": "Reporting_And_Supervised",
                "alive_supervision": alive_supervision,
            }
        },
    )
    assert "role" not in props


@pytest.mark.parametrize(
    "ready_condition, warns",
    [
        ({"process_state": "Running"}, True),
        ({"process_state": "Terminated"}, False),
    ],
)
def test_gen_config_warns_about_ignored_self_terminating(
    tmp_path, capsys, ready_condition, warns
):
    """is_self_terminating is ignored, which is reported unless the ready condition is Terminated."""
    _gen_component_properties(
        tmp_path,
        {
            "application_profile": {
                "application_type": "Native",
                "is_self_terminating": True,
            },
            "ready_condition": ready_condition,
        },
    )
    assert ("'is_self_terminating' is ignored" in capsys.readouterr().err) == warns


def test_gen_config_maps_launch_manager_section(tmp_path):
    """The launch_manager section is mapped to the top-level fields of the generated config."""
    config = {
        "schema_version": 4,
        "components": {},
        "run_targets": {"Running": {}},
        "launch_manager": {
            "initial_run_target": "Running",
            "fallback_run_target": {
                "depends_on": ["Running"],
                "transition_timeout_ms": 1500,
            },
            "alive_evaluation_cycle_ms": 250,
            "worker_threads": 8,
        },
    }
    gen_config(str(tmp_path), config, "test_input.json")
    with open(tmp_path / "test_input_gen.json") as f:
        output = json.load(f)

    assert output["initial_run_target"] == "Running"
    assert output["fallback_run_target"] == {
        "transition_timeout_ms": 1500,
        "depends_on": ["Running"],
    }
    assert output["alive_supervision"] == {"evaluation_cycle_ms": 250}
    assert output["worker_threads"] == 8


def test_gen_config_with_alive_supervision(tmp_path):
    """
    When application_type is Reporting_And_Supervised alive_supervision should be in output.
    """
    config = {
        "schema_version": 4,
        "components": {
            "app1": {
                "component_properties": {
                    "application_profile": {
                        "application_type": "Reporting_And_Supervised",
                        "alive_supervision": {
                            "reporting_cycle_ms": 1000,
                            "failed_cycles_tolerance": 3,
                            "min_indications": 1,
                            "max_indications": 5,
                        },
                    }
                },
                "deployment_config": {
                    "ready_timeout_ms": 1000,
                    "shutdown_timeout_ms": 2000,
                    "bin_dir": "/opt",
                    "sandbox": {"uid": 1000, "gid": 1000},
                },
            }
        },
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {},
        },
    }
    gen_config(str(tmp_path), config, "test_input.json")

    with open(tmp_path / "test_input_gen.json") as f:
        output = json.load(f)

    assert output["schema_version"] == 4

    props = output["components"][0]["component_properties"]
    assert props["alive_supervision"] == {
        "reporting_cycle_ms": 1000,
        "failed_cycles_tolerance": 3,
        "min_indications": 1,
        "max_indications": 5,
    }


def test_gen_config_without_alive_supervision(tmp_path):
    """
    When application_type is REPORTING (not supervised) alive_supervision should NOT be in output.
    """
    config = {
        "schema_version": 4,
        "components": {
            "app1": {
                "component_properties": {
                    "application_profile": {"application_type": "REPORTING"}
                },
                "deployment_config": {
                    "ready_timeout_ms": 1000,
                    "shutdown_timeout_ms": 2000,
                    "bin_dir": "/opt",
                    "sandbox": {"uid": 1000, "gid": 1000},
                },
            }
        },
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {},
        },
    }
    gen_config(str(tmp_path), config, "test_input.json")

    with open(tmp_path / "test_input_gen.json") as f:
        output = json.load(f)

    assert output["schema_version"] == 4

    assert "alive_supervision" not in output["components"][0]["component_properties"]


def _gen_config_with_sandbox(tmp_path, sandbox, input_filename="test_input.json"):
    """Helper: run gen_config for a single component with the given sandbox dict, and return
    the generated sandbox output dict."""
    config = {
        "schema_version": 4,
        "components": {
            "app1": {
                "component_properties": {
                    "application_profile": {"application_type": "REPORTING"}
                },
                "deployment_config": {
                    "ready_timeout_ms": 1000,
                    "shutdown_timeout_ms": 2000,
                    "bin_dir": "/opt",
                    "sandbox": {"uid": 1000, "gid": 1000, **sandbox},
                },
            }
        },
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {},
        },
    }
    gen_config(str(tmp_path), config, input_filename)

    with open(tmp_path / output_filename(input_filename)) as f:
        output = json.load(f)

    return output["components"][0]["deployment_config"]["sandbox"]


def test_gen_config_rlimit_scalar_shorthand(tmp_path):
    """A scalar rlimit value expands to an equal soft/hard pair."""
    sandbox = _gen_config_with_sandbox(tmp_path, {"rlimits": {"RLIMIT_NOFILE": 1024}})
    assert sandbox["rlimits"] == [
        {"resource": "POSIX_RLIMIT_NOFILE", "soft": 1024, "hard": 1024}
    ]


def test_gen_config_rlimit_explicit_pair(tmp_path):
    """An explicit {soft, hard} pair is passed through unchanged."""
    sandbox = _gen_config_with_sandbox(
        tmp_path, {"rlimits": {"RLIMIT_AS": {"soft": 1024, "hard": 2048}}}
    )
    assert sandbox["rlimits"] == [
        {"resource": "POSIX_RLIMIT_AS", "soft": 1024, "hard": 2048}
    ]


def test_gen_config_rlimit_unlimited_soft(tmp_path):
    """ "unlimited" in the soft position resolves to the sentinel."""
    sandbox = _gen_config_with_sandbox(
        tmp_path,
        {"rlimits": {"RLIMIT_CPU": {"soft": "unlimited", "hard": "unlimited"}}},
    )
    assert sandbox["rlimits"] == [
        {
            "resource": "POSIX_RLIMIT_CPU",
            "soft": RLIMIT_UNLIMITED_SENTINEL,
            "hard": RLIMIT_UNLIMITED_SENTINEL,
        }
    ]


def test_gen_config_rlimit_unlimited_hard_only(tmp_path):
    """ "unlimited" in the hard position resolves to the sentinel while soft stays numeric."""
    sandbox = _gen_config_with_sandbox(
        tmp_path, {"rlimits": {"RLIMIT_CPU": {"soft": 10, "hard": "unlimited"}}}
    )
    assert sandbox["rlimits"] == [
        {"resource": "POSIX_RLIMIT_CPU", "soft": 10, "hard": RLIMIT_UNLIMITED_SENTINEL}
    ]


def test_gen_config_rlimit_scalar_unlimited(tmp_path):
    """The scalar shorthand also accepts "unlimited"."""
    sandbox = _gen_config_with_sandbox(
        tmp_path, {"rlimits": {"RLIMIT_FSIZE": "unlimited"}}
    )
    assert sandbox["rlimits"] == [
        {
            "resource": "POSIX_RLIMIT_FSIZE",
            "soft": RLIMIT_UNLIMITED_SENTINEL,
            "hard": RLIMIT_UNLIMITED_SENTINEL,
        }
    ]


def test_gen_config_rlimit_soft_greater_than_hard_rejected(tmp_path):
    """soft > hard must be rejected with a message naming the component and the limit."""
    with pytest.raises(ValueError, match="app1.*RLIMIT_AS"):
        _gen_config_with_sandbox(
            tmp_path, {"rlimits": {"RLIMIT_AS": {"soft": 2048, "hard": 1024}}}
        )


def test_gen_config_rlimit_core_zero_accepted(tmp_path):
    """RLIMIT_CORE: 0 is a legitimate value (disables core dumps), not "skip"."""
    sandbox = _gen_config_with_sandbox(tmp_path, {"rlimits": {"RLIMIT_CORE": 0}})
    assert sandbox["rlimits"] == [
        {"resource": "POSIX_RLIMIT_CORE", "soft": 0, "hard": 0}
    ]


def test_gen_config_no_rlimits_omits_key(tmp_path):
    """When no rlimits are configured, the 'rlimits' key is omitted entirely."""
    sandbox = _gen_config_with_sandbox(tmp_path, {})
    assert "rlimits" not in sandbox


# ---------------------------------------------------------------------------
# sandbox.rlimits schema validation
# ---------------------------------------------------------------------------


def _config_with_rlimits(rlimits):
    config = _minimal_config_with_ready_timeout_ms(500)
    config["components"] = {
        "app1": {
            "component_properties": {
                "binary_name": "app1",
                "application_profile": {"application_type": "Native"},
            },
            "deployment_config": {"sandbox": {"uid": 0, "gid": 0, "rlimits": rlimits}},
        }
    }
    return config


def test_schema_rejects_unknown_rlimit_key(schema_file):
    """Any limit outside the POSIX seven is rejected at config-compile time."""
    schema = load_json_file(schema_file)
    assert (
        schema_validation(_config_with_rlimits({"RLIMIT_MEMLOCK": 1}), schema) is False
    )


@pytest.mark.parametrize("bad_key", ["as", "rlimit_as", "RLIMIT_as"])
def test_schema_rejects_non_exact_rlimit_key_spelling(schema_file, bad_key):
    """Keys are matched exactly and case-sensitively; no spelling is normalised."""
    schema = load_json_file(schema_file)
    assert schema_validation(_config_with_rlimits({bad_key: 1}), schema) is False


def test_schema_rejects_negative_rlimit_value(schema_file):
    schema = load_json_file(schema_file)
    assert (
        schema_validation(_config_with_rlimits({"RLIMIT_NOFILE": -1}), schema) is False
    )


def test_schema_rejects_non_integer_rlimit_value(schema_file):
    schema = load_json_file(schema_file)
    assert (
        schema_validation(_config_with_rlimits({"RLIMIT_NOFILE": 1.5}), schema) is False
    )


def test_schema_rejects_arbitrary_string_rlimit_value(schema_file):
    """Only the literal "unlimited" is accepted as a string value."""
    schema = load_json_file(schema_file)
    assert (
        schema_validation(_config_with_rlimits({"RLIMIT_NOFILE": "max"}), schema)
        is False
    )


def test_schema_accepts_rlimit_core_zero(schema_file):
    """Regression guard: the schema must not copy the outgoing max_* options'
    exclusiveMinimum: 0, which would reject the meaningful value 0."""
    schema = load_json_file(schema_file)
    assert schema_validation(_config_with_rlimits({"RLIMIT_CORE": 0}), schema) is True


def test_schema_accepts_unlimited_in_both_positions(schema_file):
    schema = load_json_file(schema_file)
    rlimits = {"RLIMIT_CPU": {"soft": "unlimited", "hard": "unlimited"}}
    assert schema_validation(_config_with_rlimits(rlimits), schema) is True


def test_gen_config_without_affinity_mask(tmp_path):
    """affinity_mask should be absent from the output when not configured."""
    config = {
        "schema_version": 4,
        "components": {
            "app1": {
                "component_properties": {
                    "application_profile": {"application_type": "REPORTING"}
                },
                "deployment_config": {
                    "ready_timeout_ms": 1000,
                    "shutdown_timeout_ms": 2000,
                    "bin_dir": "/opt",
                    "sandbox": {
                        "uid": 1000,
                        "gid": 1000,
                    },
                },
            }
        },
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {},
        },
    }
    gen_config(str(tmp_path), config, "test_input.json")

    with open(tmp_path / "test_input_gen.json") as f:
        output = json.load(f)

    sandbox = output["components"][0]["deployment_config"]["sandbox"]
    assert "affinity_mask" not in sandbox


def test_gen_config_affinity_mask(tmp_path):
    """A configured affinity mask is converted from hexadecimal to an integer."""
    sandbox = _gen_config_with_sandbox(tmp_path, {"affinity_mask": "0x3"})
    assert sandbox["affinity_mask"] == 3


def test_gen_config_umask(tmp_path):
    """A configured umask is converted from an octal string to an integer."""
    sandbox = _gen_config_with_sandbox(tmp_path, {"umask": "027"})
    assert sandbox["umask"] == 0o027


def test_gen_config_umask_default(tmp_path):
    """Without a configured umask, the default "077" is used."""
    sandbox = _gen_config_with_sandbox(tmp_path, {})
    assert sandbox["umask"] == 0o077


@pytest.mark.parametrize(
    "value,expected",
    [
        ("0x3", 3),
        ("0X3", 3),
        ("0xff", 255),
        ("0xFF", 255),
        ("0x00000001", 1),
        ("0xFFFFFFFFFFFFFFFF", 0xFFFFFFFFFFFFFFFF),
    ],
)
def test_parse_affinity_mask_accepts_valid_values(value, expected):
    assert parse_affinity_mask(value, "app1") == expected


@pytest.mark.parametrize(
    "value",
    [
        "0x0",
        "3",
        "0xZZ",
        3,
        None,
    ],
)
def test_parse_affinity_mask_rejects_invalid_values(value):
    with pytest.raises(ValueError):
        parse_affinity_mask(value, "app1")


def test_gen_config_output_filename_matches_spec(tmp_path):
    """Output files should follow the {stem}_gen.json pattern."""
    config = {
        "schema_version": 4,
        "components": {},
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {},
        },
    }
    gen_config(str(tmp_path), config, "my_config.json")
    with open(tmp_path / "my_config_gen.json") as f:
        output = json.load(f)
    assert output["schema_version"] == 4
    assert (tmp_path / "my_config_gen.json").exists()


def test_gen_config_env_variables_list_format(tmp_path):
    """environmental_variables should be output as a list of {key, value} dicts."""
    config = {
        "schema_version": 4,
        "components": {
            "app1": {
                "component_properties": {
                    "application_profile": {"application_type": "REPORTING"}
                },
                "deployment_config": {
                    "ready_timeout_ms": 1000,
                    "shutdown_timeout_ms": 2000,
                    "bin_dir": "/opt",
                    "sandbox": {"uid": 1000, "gid": 1000},
                    "environmental_variables": {"FOO": "bar", "BAZ": "qux"},
                },
            }
        },
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {},
        },
    }
    gen_config(str(tmp_path), config, "test_input.json")

    with open(tmp_path / "test_input_gen.json") as f:
        output = json.load(f)

    assert output["schema_version"] == 4

    env = output["components"][0]["deployment_config"]["environmental_variables"]
    assert isinstance(env, list)
    assert len(env) == 2
    env_dict = {e["key"]: e["value"] for e in env}
    assert env_dict["FOO"] == "bar"
    assert env_dict["BAZ"] == "qux"


def test_gen_config_run_target_with_dependencies(tmp_path):
    """Run Targets with depends_on should include that field in output."""
    config = {
        "schema_version": 4,
        "components": {
            "comp1": {
                "component_properties": {
                    "application_profile": {"application_type": "REPORTING"}
                },
                "deployment_config": {
                    "ready_timeout_ms": 1000,
                    "shutdown_timeout_ms": 2000,
                    "bin_dir": "/opt",
                    "sandbox": {"uid": 1000, "gid": 1000},
                },
            },
            "comp2": {
                "component_properties": {
                    "application_profile": {"application_type": "NOT_REPORTING"}
                },
                "deployment_config": {
                    "ready_timeout_ms": 1000,
                    "shutdown_timeout_ms": 2000,
                    "bin_dir": "/opt",
                    "sandbox": {"uid": 1000, "gid": 1000},
                },
            },
        },
        "run_targets": {
            "RT1": {"depends_on": ["comp1"]},
            "RT2": {"depends_on": ["comp2"], "description": "desc"},
        },
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {},
            "alive_evaluation_cycle_ms": 500,
        },
    }
    gen_config(str(tmp_path), config, "test_input.json")

    with open(tmp_path / "test_input_gen.json") as f:
        output = json.load(f)

    assert output["schema_version"] == 4

    rt_names = {rt["name"] for rt in output["run_targets"]}
    assert "RT1" in rt_names and "RT2" in rt_names
    rt_map = {rt["name"]: rt for rt in output["run_targets"]}
    assert rt_map["RT1"]["depends_on"] == ["comp1"]
    assert rt_map["RT2"]["depends_on"] == ["comp2"]


def test_gen_config_recovery_action_switch_run_target(tmp_path):
    """recovery_action with switch_run_target should output the run_target correctly."""
    config = {
        "schema_version": 4,
        "components": {},
        "run_targets": {
            "Startup": {
                "recovery_action": {"switch_run_target": {"run_target": "fallback_rt"}}
            }
        },
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {},
        },
    }
    gen_config(str(tmp_path), config, "test_input.json")

    with open(tmp_path / "test_input_gen.json") as f:
        output = json.load(f)

    assert output["schema_version"] == 4

    rt_map = {rt["name"]: rt for rt in output["run_targets"]}
    assert rt_map["Startup"]["recovery_action"]["run_target"] == "fallback_rt"


def _gen_component_recovery_action(tmp_path, recovery_action):
    config = {
        "schema_version": 4,
        "components": {
            "c1": {
                "component_properties": {
                    "application_profile": {"application_type": "REPORTING"}
                },
                "deployment_config": {
                    "ready_timeout_ms": 1000,
                    "shutdown_timeout_ms": 2000,
                    "bin_dir": "/opt",
                    "sandbox": {"uid": 1000, "gid": 1000},
                    "recovery_action": recovery_action,
                },
            }
        },
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {},
        },
    }
    gen_config(str(tmp_path), config, "test.json")
    with open(tmp_path / "test_gen.json") as f:
        return json.load(f)["components"][0]["deployment_config"]


def test_gen_config_component_recovery_action_restart(tmp_path):
    """A component restart recovery action is mapped to an empty RestartAction."""
    depl = _gen_component_recovery_action(tmp_path, {"restart": {}})
    assert depl["recovery_action"] == {"restart": {}}


def test_gen_config_component_recovery_action_switch_run_target(tmp_path):
    """A component switch_run_target recovery action is mapped to a SwitchRunTargetAction."""
    depl = _gen_component_recovery_action(
        tmp_path, {"switch_run_target": {"run_target": "fallback_run_target"}}
    )
    assert depl["recovery_action"] == {
        "switch_run_target": {"run_target": "fallback_run_target"}
    }


def test_gen_config_component_recovery_action_unknown_rejected(tmp_path):
    """An unknown component recovery action is rejected instead of silently dropped."""
    with pytest.raises(ValueError, match="unsupported recovery_action"):
        _gen_component_recovery_action(tmp_path, {"unknown": {}})


def _config_with_component_recovery_action(recovery_action):
    config = _config_with_rlimits({})
    config["components"]["app1"]["deployment_config"]["recovery_action"] = (
        recovery_action
    )
    return config


def test_schema_accepts_component_restart(schema_file):
    schema = load_json_file(schema_file)
    config = _config_with_component_recovery_action({"restart": {}})
    assert schema_validation(config, schema) is True


@pytest.mark.parametrize(
    "restart",
    [{"number_of_attempts": 1}, {"delay_before_restart_ms": 0}],
    ids=["number_of_attempts", "delay_before_restart_ms"],
)
def test_schema_rejects_component_restart_parameters(schema_file, restart):
    """restart has no parameters of its own; it uses the activation_retry_* settings."""
    schema = load_json_file(schema_file)
    config = _config_with_component_recovery_action({"restart": restart})
    assert schema_validation(config, schema) is False


def test_schema_rejects_component_restart_and_switch_run_target(schema_file):
    schema = load_json_file(schema_file)
    config = _config_with_component_recovery_action(
        {"restart": {}, "switch_run_target": {"run_target": "fallback_run_target"}}
    )
    assert schema_validation(config, schema) is False


def test_schema_rejects_run_target_restart(schema_file):
    schema = load_json_file(schema_file)
    config = _config_with_component_recovery_action({"restart": {}})
    config["run_targets"]["Startup"] = {"recovery_action": {"restart": {}}}
    assert schema_validation(config, schema) is False


def test_gen_config_scheduling_policy_mapping(tmp_path):
    """scheduling_policy should be mapped: SCHED_OTHER->OTHER, SCHED_FIFO->FIFO, SCHED_RR->RR."""
    for src, expected in SCHED_POLICY_MAP.items():
        config = {
            "schema_version": 4,
            "components": {
                "c1": {
                    "component_properties": {
                        "application_profile": {"application_type": "REPORTING"}
                    },
                    "deployment_config": {
                        "ready_timeout_ms": 1000,
                        "shutdown_timeout_ms": 2000,
                        "bin_dir": "/opt",
                        "sandbox": {"uid": 1000, "gid": 1000, "scheduling_policy": src},
                    },
                }
            },
            "run_targets": {"Startup": {}},
            "launch_manager": {
                "initial_run_target": "Startup",
                "fallback_run_target": {"transition_timeout_ms": 1},
            },
        }
        gen_config(str(tmp_path), config, "test.json")
        with open(tmp_path / "test_gen.json") as f:
            output = json.load(f)
        assert output["schema_version"] == 4
        assert (
            output["components"][0]["deployment_config"]["sandbox"]["scheduling_policy"]
            == expected
        )
        tmp_path.joinpath("test_gen.json").unlink()


def _activation_retry_config(key, defaults_value=None, component_value=None):
    depl = {
        "ready_timeout_ms": 1000,
        "shutdown_timeout_ms": 2000,
        "bin_dir": "/opt",
        "sandbox": {"uid": 1000, "gid": 1000},
    }
    if component_value is not None:
        depl[key] = component_value
    config = {
        "schema_version": 4,
        "components": {
            name: {
                "component_properties": {
                    "application_profile": {"application_type": "REPORTING"}
                },
                "deployment_config": dict(depl),
            }
            for name in ["c1"]
        },
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {"transition_timeout_ms": 1},
        },
    }
    if defaults_value is not None:
        config["defaults"] = {"deployment_config": {key: defaults_value}}
        config["components"]["c2"] = {
            "component_properties": {
                "application_profile": {"application_type": "REPORTING"}
            },
            "deployment_config": {k: v for k, v in depl.items() if k != key},
        }
    return config


def _generated_activation_retry(tmp_path, config, key):
    gen_config(str(tmp_path), config, "test.json")
    with open(tmp_path / "test_gen.json") as f:
        output = json.load(f)
    return {c["name"]: c["deployment_config"][key] for c in output["components"]}


@pytest.mark.parametrize("key", ["activation_attempts", "activation_retry_delay_ms"])
def test_gen_config_activation_retry_passed_through(tmp_path, key):
    """An activation_attempts / activation_retry_delay_ms value set on a component is passed through to the output."""
    config = _activation_retry_config(key, component_value=3)
    assert _generated_activation_retry(tmp_path, config, key) == {"c1": 3}


@pytest.mark.parametrize(
    "key, expected_default",
    [("activation_attempts", 1), ("activation_retry_delay_ms", 0)],
)
def test_gen_config_activation_retry_default(tmp_path, key, expected_default):
    """An activation_attempts / activation_retry_delay_ms value absent everywhere results in its default."""
    config = preprocess_defaults(score_defaults, _activation_retry_config(key))
    assert _generated_activation_retry(tmp_path, config, key) == {
        "c1": expected_default
    }


@pytest.mark.parametrize("key", ["activation_attempts", "activation_retry_delay_ms"])
def test_gen_config_activation_retry_inherited_and_overridden(tmp_path, key):
    """An activation_attempts / activation_retry_delay_ms value from defaults is inherited, a component value overrides it."""
    config = _activation_retry_config(key, defaults_value=4, component_value=1)
    config = preprocess_defaults(score_defaults, config)
    assert _generated_activation_retry(tmp_path, config, key) == {"c1": 1, "c2": 4}


## TODO
def test_gen_config_unmapped_scheduling_policy(tmp_path):
    """An unknown scheduling_policy should pass through unchanged."""
    config = {
        "schema_version": 4,
        "components": {
            "c1": {
                "component_properties": {
                    "application_profile": {"application_type": "REPORTING"}
                },
                "deployment_config": {
                    "ready_timeout_ms": 1000,
                    "shutdown_timeout_ms": 2000,
                    "bin_dir": "/opt",
                    "sandbox": {
                        "uid": 1000,
                        "gid": 1000,
                        "scheduling_policy": "SCHED_DEADLINE",
                    },
                },
            }
        },
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {"transition_timeout_ms": 1},
        },
    }
    gen_config(str(tmp_path), config, "test.json")

    with open(tmp_path / "test_gen.json") as f:
        output = json.load(f)

    assert output["schema_version"] == 4

    # SCHED_DEADLINE is NOT in SCHED_POLICY_MAP so it should pass through
    assert (
        output["components"][0]["deployment_config"]["sandbox"]["scheduling_policy"]
        == "SCHED_DEADLINE"
    )


def test_gen_config_with_empty_components_list_generates_empty_array(tmp_path):
    """An empty components dict should produce an empty components list."""
    config = {
        "schema_version": 4,
        "components": {},
        "run_targets": {"Startup": {}},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {},
        },
    }
    gen_config(str(tmp_path), config, "test_input.json")

    with open(tmp_path / "test_input_gen.json") as f:
        output = json.load(f)

    assert output["schema_version"] == 4
    assert output["components"] == []


# ---------------------------------------------------------------------------
# output_filename
# ---------------------------------------------------------------------------


def test_output_filename_basic():
    assert output_filename("test.json") == "test_gen.json"


def test_output_filename_multiple_dots():
    assert output_filename("my.config.json") == "my.config_gen.json"


def test_output_filename_no_extension():
    assert output_filename("config") == "config_gen.json"


def test_output_filename_dot_in_name():
    assert output_filename("v1.2.config.json") == "v1.2.config_gen.json"


# ---------------------------------------------------------------------------
# get_working_dir
# ---------------------------------------------------------------------------


def test_get_working_dir_explicit():
    assert (
        get_working_dir({"working_dir": "/app/work", "bin_dir": "/opt"}) == "/app/work"
    )


def test_get_working_dir_defaults_to_bin_dir():
    assert get_working_dir({"bin_dir": "/opt/app"}) == "/opt/app"


def test_get_working_dir_empty_string_falls_back():
    """
    Empty string working_dir is falsy -- get_working_dir returns the empty string
    because deployment_config.get() finds the key (value is empty but present).
    """
    # The actual implementation returns "" when working_dir is "" because it only
    # falls back when the key is absent, not when it's empty.
    assert get_working_dir({"working_dir": "", "bin_dir": "/opt/app"}) == ""


# ---------------------------------------------------------------------------
# is_supervised
# ---------------------------------------------------------------------------


@pytest.mark.parametrize(
    "app_type, expected",
    [
        ("State_Manager", True),
        ("Reporting_And_Supervised", True),
        ("REPORTING", False),
        ("NOT_REPORTING", False),
        ("Supervised_Only", False),
        ("", False),
    ],
)
def test_is_supervised(app_type, expected):
    assert is_supervised(app_type) is True if expected else not expected


# ---------------------------------------------------------------------------
# load_json_file
# ---------------------------------------------------------------------------


def test_load_json_file(tmp_path):
    """load_json_file should parse and return a valid JSON object."""
    content = {"key": "value", "list": [1, 2, 3]}
    json_file = tmp_path / "test_config.json"
    json_file.write_text(json.dumps(content))

    result = load_json_file(str(json_file))
    assert result == content


def test_load_json_file_nonexistent(tmp_path):
    """load_json_file should raise FileNotFoundError for a missing file."""
    json_file = tmp_path / "nonexistent.json"
    with pytest.raises(FileNotFoundError):
        load_json_file(str(json_file))


# ---------------------------------------------------------------------------
# schema_validation
# ---------------------------------------------------------------------------


def test_schema_validation_smoke():
    """Smoke test that schema_validation works (jsonschema is installed and functional)."""
    schema = {
        "$schema": "https://json-schema.org/draft/2020-12/schema",
        "type": "object",
        "properties": {
            "name": {"type": "string"},
            "count": {"type": "integer"},
        },
        "required": ["name"],
    }
    # Valid config
    assert schema_validation({"name": "test", "count": 42}, schema) is True
    # Invalid config (missing required field)
    assert schema_validation({"count": 42}, schema) is False


def _minimal_config_with_ready_timeout_ms(ready_timeout_ms):
    return {
        "schema_version": 4,
        "components": {},
        "run_targets": {},
        "launch_manager": {
            "initial_run_target": "Startup",
            "fallback_run_target": {"depends_on": []},
        },
        "defaults": {
            "deployment_config": {
                "ready_timeout_ms": ready_timeout_ms,
                "shutdown_timeout_ms": 500,
            }
        },
    }


def test_schema_validation_rejects_out_of_range_ms_field(schema_file):
    """
    Timing fields are now integer milliseconds directly in the schema (see #635); the schema
    itself, not lifecycle_config.py, is responsible for rejecting negative, non-integer and
    overflowing values.
    """
    schema = load_json_file(schema_file)

    assert schema_validation(_minimal_config_with_ready_timeout_ms(500), schema) is True
    assert schema_validation(_minimal_config_with_ready_timeout_ms(-1), schema) is False
    assert (
        schema_validation(_minimal_config_with_ready_timeout_ms(1.5), schema) is False
    )
    assert (
        schema_validation(_minimal_config_with_ready_timeout_ms(4294967296), schema)
        is False
    )


def test_schema_validation_requires_fallback_run_target(schema_file):
    """fallback_run_target is a mandatory property of the launch_manager section in the schema."""
    schema = load_json_file(schema_file)

    config = _minimal_config_with_ready_timeout_ms(500)
    assert schema_validation(config, schema) is True

    del config["launch_manager"]["fallback_run_target"]
    assert schema_validation(config, schema) is False


@pytest.mark.parametrize(
    "key, value",
    [
        ("initial_run_target", "Startup"),
        ("fallback_run_target", {"depends_on": []}),
        ("alive_supervision", {"evaluation_cycle_ms": 500}),
    ],
)
def test_schema_validation_rejects_launch_manager_settings_at_top_level(
    schema_file, key, value
):
    """The Launch Manager settings of schema version 3 are only accepted in the launch_manager section."""
    schema = load_json_file(schema_file)

    config = _minimal_config_with_ready_timeout_ms(500)
    config[key] = value
    assert schema_validation(config, schema) is False


@pytest.mark.parametrize(
    "key, value",
    [
        ("launch_manager", {"alive_evaluation_cycle_ms": 100}),
        ("alive_supervision", {"evaluation_cycle_ms": 100}),
    ],
)
def test_schema_validation_rejects_launch_manager_settings_in_defaults(
    schema_file, key, value
):
    """The Launch Manager settings are configured only once, so the defaults section does not accept them."""
    schema = load_json_file(schema_file)

    config = _minimal_config_with_ready_timeout_ms(500)
    config["defaults"][key] = value
    assert schema_validation(config, schema) is False


def test_schema_validation_requires_launch_manager_section(schema_file):
    """The launch_manager section and its initial_run_target are mandatory in the schema."""
    schema = load_json_file(schema_file)

    config = _minimal_config_with_ready_timeout_ms(500)
    del config["launch_manager"]["initial_run_target"]
    assert schema_validation(config, schema) is False

    config = _minimal_config_with_ready_timeout_ms(500)
    del config["launch_manager"]
    assert schema_validation(config, schema) is False


@pytest.mark.parametrize(
    "value, valid",
    [(1, True), (4294967295, True), (0, False), (4294967296, False), (1.5, False)],
)
def test_schema_validation_alive_evaluation_cycle_ms_range(schema_file, value, valid):
    """launch_manager.alive_evaluation_cycle_ms accepts integers from 1 to 4294967295."""
    schema = load_json_file(schema_file)

    config = _minimal_config_with_ready_timeout_ms(500)
    config["launch_manager"]["alive_evaluation_cycle_ms"] = value
    assert schema_validation(config, schema) is valid


@pytest.mark.parametrize(
    "value, valid",
    [(4, True), (64, True), (3, False), (65, False), (8.5, False)],
)
def test_schema_validation_worker_threads_range(schema_file, value, valid):
    """launch_manager.worker_threads accepts integers from 4 to 64."""
    schema = load_json_file(schema_file)

    config = _minimal_config_with_ready_timeout_ms(500)
    config["launch_manager"]["worker_threads"] = value
    assert schema_validation(config, schema) is valid
