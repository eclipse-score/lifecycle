#!/usr/bin/env python3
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

import argparse
from copy import deepcopy
import json
import os
import sys
from pathlib import Path
from typing import Dict, Any

score_defaults = json.loads("""
{
    "deployment_config": {
        "ready_timeout_ms": 500,
        "shutdown_timeout_ms": 500,
        "environmental_variables": {},
        "bin_dir": "/opt",
        "activation_attempts": 1,
        "activation_retry_delay_ms": 0,
        "recovery_action": {
            "switch_run_target": {
                "run_target": "fallback_run_target"
            }
        },
        "sandbox": {
            "uid": 1000,
            "gid": 1000,
            "supplementary_group_ids": [],
            "security_policy": "",
            "scheduling_policy": "SCHED_OTHER",
            "scheduling_priority": 0,
            "rlimits": {},
            "umask": "077"
        }
    },
    "component_properties": {
        "depends_on": [],
        "process_arguments": [],
        "ready_condition": {
            "running_reported": {}
        },
        "alive_supervision": {
            "enabled": false,
            "reporting_cycle_ms": 500,
            "failed_cycles_tolerance": 2,
            "min_indications": 1,
            "max_indications": 3
        }
    },
    "run_target": {
        "description": "",
        "depends_on": [],
        "transition_timeout_ms": 3000,
        "recovery_action": {
            "switch_run_target": {
                "run_target": "fallback_run_target"
            }
        }
    },
    "launch_manager": {
        "alive_supervision": {
            "enabled": true,
            "evaluation_cycle_ms": 500
        },
        "worker_threads": 16
    }
}
""")


def report_error(message):
    print(f"Error: {message}", file=sys.stderr)


def report_warning(message):
    print(f"Warning: {message}", file=sys.stderr)


# There are various dictionaries in the config where only a single entry is allowed.
# We do not want to merge the defaults with the user specified values for these dictionaries.
not_merging_dicts = ["recovery_action", "ready_condition"]


# Settings of "component_properties" which only apply to a component with a process. They are
# ignored from the defaults for a component without "binary_name", and not allowed in its own
# configuration. Exception: such a component may configure a ready condition which needs no
# process (see process_ready_conditions).
process_only_component_properties = [
    "process_arguments",
    "ready_condition",
    "alive_supervision",
    "role",
]

# Settings of "deployment_config" which only apply to a component with a process, see above.
process_only_deployment_config = [
    "bin_dir",
    "working_dir",
    "environmental_variables",
    "sandbox",
    "shutdown_timeout_ms",
]

# Ready conditions which wait for something the process does, so they require "binary_name".
process_ready_conditions = ["process_started", "running_reported", "process_exited"]


def has_process(component_properties):
    """A component runs a process if and only if it sets "binary_name"."""
    return "binary_name" in component_properties


# Defaults for the optional fields of a "file_state" ready condition.
# note: these are only default when a file_state is configured so it's no in
# the main default config.
file_state_defaults: Dict[str, Any] = {
    "state": "Exists",
    "polling_interval_ms": 10,
}


def load_json_file(file_path: str) -> Dict[str, Any]:
    """Load and parse a JSON file."""
    with open(file_path, "r") as file:
        return json.load(file)


def get_working_dir(deployment_config):
    """
    Get the working directory for a component. If not specified, default to the bin_dir.
    """
    return deployment_config.get("working_dir", deployment_config["bin_dir"])


def apply_file_state_defaults(ready_condition):
    """Fill in the optional fields of a "file_state" ready condition with
    their defaults. Only done if a "file_state" ready condition is configured.
    """
    file_state = ready_condition.get("file_state")
    is_configured = isinstance(file_state, dict)
    if not is_configured:
        return

    # user config takes precedence over the defaults
    merged = dict(file_state_defaults)
    merged.update(file_state)
    ready_condition["file_state"] = {**merged}


def preprocess_defaults(global_defaults, config):
    """
    This function takes the input configuration and fills in any missing fields with default values.
    The resulting file with have no "defaults" entry anymore, but looks like if the user had specified all the fields explicitly.
    """
    config = deepcopy(config)

    def dict_merge(dict_a, dict_b):
        """
        Merges dict_a and dict_b, whereas dict_b takes precedence if the same key exists in both dicts.
        """

        def dict_merge_recursive(dict_a, dict_b):
            for key, value in dict_b.items():
                if (
                    key in dict_a
                    and isinstance(dict_a[key], dict)
                    and isinstance(value, dict)
                ):
                    # For certain dictionaries, we do not want to merge the defaults with the user specified values
                    if key in not_merging_dicts:
                        dict_a[key] = value
                    else:
                        dict_a[key] = dict_merge(dict_a[key], value)
                elif key not in dict_a:
                    # Value only exists in dict_b, just add it to dict_a
                    dict_a[key] = value
                else:
                    # For lists, we want to overwrite the content
                    if isinstance(value, list):
                        dict_a[key] = value
                    # For primitive types, we want to take the one from dict_b
                    else:
                        dict_a[key] = value
            return dict_a

        # We are changing the content of dict_a, so we need a deep copy
        return dict_merge_recursive(deepcopy(dict_a), dict_b)

    config_defaults = config.get("defaults", {})
    # Starting with global_defaults, then applying the defaults from the config on top.
    # This is to ensure that any defaults specified in the input config will override the hardcoded defaults in global_defaults.
    merged_defaults = dict_merge(global_defaults, config_defaults)

    new_config = {}
    new_config["schema_version"] = config.get("schema_version")
    new_config["components"] = {}
    components = config.get("components", {})
    for component_name, component_config in components.items():
        # print("Processing component:", component_name)
        new_config["components"][component_name] = {}
        new_config["components"][component_name]["description"] = component_config.get(
            "description", ""
        )
        # Here we start with the merged defaults, then apply the component config on top, so that any fields specified in the component config will override the defaults.
        new_config["components"][component_name]["component_properties"] = dict_merge(
            merged_defaults["component_properties"],
            component_config.get("component_properties", {}),
        )
        new_config["components"][component_name]["deployment_config"] = dict_merge(
            merged_defaults["deployment_config"],
            component_config.get("deployment_config", {}),
        )

        own_properties = component_config.get("component_properties", {})
        if not has_process(own_properties):
            # Defaults which only apply to a process are ignored. A component without a process
            # must not set them itself, which custom_validations_before_defaults checks.
            cp = new_config["components"][component_name]["component_properties"]
            for key in process_only_component_properties:
                if key not in own_properties:
                    cp.pop(key, None)
            dc = new_config["components"][component_name]["deployment_config"]
            for key in process_only_deployment_config:
                dc.pop(key, None)

        apply_file_state_defaults(
            new_config["components"][component_name]["component_properties"].get(
                "ready_condition", {}
            )
        )

    new_config["run_targets"] = {}
    for run_target, run_target_config in config.get("run_targets", {}).items():
        new_config["run_targets"][run_target] = dict_merge(
            merged_defaults["run_target"], run_target_config
        )

    # The settings of the Launch Manager itself are configured only once, so the "defaults"
    # of the input config do not apply to them.
    launch_manager_config = config.get("launch_manager", {})
    new_config["launch_manager"] = dict_merge(
        global_defaults.get("launch_manager", {}), launch_manager_config
    )

    # Exception: the fallback Run Target inherits from the Run Target defaults.
    if "fallback_run_target" in launch_manager_config:
        fallback_defaults = {
            "description": "",
            "depends_on": [],
            "transition_timeout_ms": merged_defaults["run_target"][
                "transition_timeout_ms"
            ],
        }
        new_config["launch_manager"]["fallback_run_target"] = dict_merge(
            fallback_defaults, launch_manager_config["fallback_run_target"]
        )

    # print(json.dumps(new_config, indent=4))

    return new_config


SCHED_POLICY_MAP = {
    "SCHED_OTHER": "OTHER",
    "SCHED_FIFO": "FIFO",
    "SCHED_RR": "RR",
}

# Special value for "unlimited" used for rlimits
RLIMIT_UNLIMITED_SENTINEL = 0xFFFFFFFFFFFFFFFF

# Maps user enum to the flatbuffer internal enum (which must differ in name from the libc constants)
RLIMIT_KEY_TO_ENUM = {
    "RLIMIT_AS": "POSIX_RLIMIT_AS",
    "RLIMIT_CORE": "POSIX_RLIMIT_CORE",
    "RLIMIT_CPU": "POSIX_RLIMIT_CPU",
    "RLIMIT_DATA": "POSIX_RLIMIT_DATA",
    "RLIMIT_FSIZE": "POSIX_RLIMIT_FSIZE",
    "RLIMIT_NOFILE": "POSIX_RLIMIT_NOFILE",
    "RLIMIT_STACK": "POSIX_RLIMIT_STACK",
}


def resolve_rlimit_bound(value):
    """Resolve a single rlimit bound (an integer, or the literal "unlimited") to the integer
    stored on the wire."""
    return RLIMIT_UNLIMITED_SENTINEL if value == "unlimited" else value


def build_rlimits(component_name, sandbox):
    """Build the list of flatbuffer rlimit entries for one component's sandbox.rlimits.

    Raises ValueError if a limit's soft bound exceeds its hard bound (treating "unlimited" as
    the maximum), naming the component and the limit.
    """
    rlimits_out = []
    for key, value in sandbox.get("rlimits", {}).items():
        if isinstance(value, dict):
            soft_raw, hard_raw = value["soft"], value["hard"]
        else:
            # A scalar is shorthand for an equal soft/hard pair.
            soft_raw, hard_raw = value, value

        soft = resolve_rlimit_bound(soft_raw)
        hard = resolve_rlimit_bound(hard_raw)
        if soft > hard:
            raise ValueError(
                f"Component '{component_name}': sandbox.rlimits.{key} has soft ({soft_raw}) "
                f"greater than hard ({hard_raw})."
            )

        rlimits_out.append(
            {"resource": RLIMIT_KEY_TO_ENUM[key], "soft": soft, "hard": hard}
        )
    return rlimits_out


def parse_affinity_mask(value, component_name):
    """Convert the user-facing hex string (e.g. "0x3") into the uint64 the flatbuffer expects."""
    if not isinstance(value, str) or not value.lower().startswith("0x"):
        raise ValueError(
            f"Component '{component_name}': affinity_mask must be a hexadecimal string "
            f'such as "0x3" with the "0x" prefix, but got {value!r}.'
        )
    try:
        mask = int(value, 16)
    except ValueError:
        raise ValueError(
            f"Component '{component_name}': affinity_mask must be a hexadecimal string "
            f'such as "0x3", but got {value!r}.'
        )

    if mask < 1 or mask > 0xFFFFFFFFFFFFFFFF:
        raise ValueError(
            f"Component '{component_name}': affinity_mask must select at least one core "
            f"and at most 64 cores, but got {value!r}."
        )
    return mask


def output_filename(input_filename):
    stem = Path(input_filename).stem
    return f"{stem}_gen.json"


def gen_sandbox(component_name, sandbox):
    """Generates the flatbuffer sandbox configuration of a component with a process."""
    sched_policy = SCHED_POLICY_MAP.get(
        sandbox.get("scheduling_policy", "SCHED_OTHER"),
        sandbox.get("scheduling_policy", "OTHER"),
    )

    sandbox_out = {
        "uid": sandbox["uid"],
        "gid": sandbox["gid"],
        "supplementary_group_ids": sandbox.get("supplementary_group_ids", []),
        "security_policy": sandbox.get("security_policy", ""),
        "scheduling_policy": sched_policy,
        "scheduling_priority": sandbox.get("scheduling_priority", 0),
        # The schema only accepts octal strings up to "0777".
        "umask": int(sandbox.get("umask", "077"), 8),
    }

    rlimits_out = build_rlimits(component_name, sandbox)
    if rlimits_out:
        sandbox_out["rlimits"] = rlimits_out

    if "affinity_mask" in sandbox:
        sandbox_out["affinity_mask"] = parse_affinity_mask(
            sandbox["affinity_mask"], component_name
        )
    return sandbox_out


def gen_config(output_dir, config, input_filename):
    """
    This function generates the launch manger flatbuffer json configuration file based on the input configuration.
    Input:
        output_dir: The directory where the generated file should be saved
        config: The preprocessed user json configuration, with all defaults applied
        input_filename: The filename of the user provided json configuration

    Output:
        The launch manager configuration file in output_dir, with the same name as the input
        configuration + "_gen" suffix to avoid naming collision
    """
    out = {}
    schema_version = config.get("schema_version")
    if schema_version is not None:
        out["schema_version"] = schema_version

    out["components"] = []
    for component_name, component_config in config["components"].items():
        comp_props = component_config["component_properties"]
        depl_cfg = component_config["deployment_config"]
        with_process = has_process(comp_props)

        component = {"name": component_name}

        props = {}
        if with_process:
            props["binary_name"] = comp_props["binary_name"]
        props["depends_on"] = comp_props.get("depends_on", [])
        if with_process:
            props["process_arguments"] = comp_props.get("process_arguments", [])
        if "ready_condition" in comp_props:
            props["ready_condition"] = comp_props["ready_condition"]
        # "enabled" only exists in the user configuration: without supervision the flatbuffer
        # configuration has no alive_supervision at all.
        alive_sup = comp_props.get("alive_supervision", {})
        if alive_sup.get("enabled", False):
            props["alive_supervision"] = {
                "reporting_cycle_ms": alive_sup["reporting_cycle_ms"],
                "failed_cycles_tolerance": alive_sup["failed_cycles_tolerance"],
                "min_indications": alive_sup["min_indications"],
                "max_indications": alive_sup["max_indications"],
            }
        if "role" in comp_props:
            props["role"] = comp_props["role"]
        component["component_properties"] = props

        deployment = {"ready_timeout_ms": depl_cfg["ready_timeout_ms"]}
        if with_process:
            deployment["shutdown_timeout_ms"] = depl_cfg["shutdown_timeout_ms"]
            deployment["bin_dir"] = depl_cfg["bin_dir"]
            # Default the working directory to bin_dir (the directory the
            # executable lives in) when not set explicitly.
            deployment["working_dir"] = get_working_dir(depl_cfg)
        deployment["activation_attempts"] = depl_cfg.get("activation_attempts", 1)
        deployment["activation_retry_delay_ms"] = depl_cfg.get(
            "activation_retry_delay_ms", 0
        )
        if with_process:
            deployment["sandbox"] = gen_sandbox(component_name, depl_cfg["sandbox"])

        env_vars = depl_cfg.get("environmental_variables", {})
        if env_vars:
            deployment["environmental_variables"] = [
                {"key": k, "value": v} for k, v in env_vars.items()
            ]

        if "recovery_action" in depl_cfg:
            ra = depl_cfg["recovery_action"]
            if "switch_run_target" in ra:
                deployment["recovery_action"] = {
                    "switch_run_target": {
                        "run_target": ra["switch_run_target"]["run_target"]
                    }
                }
            elif "restart" in ra:
                # The restart reuses activation_attempts / activation_retry_delay_ms,
                # so it has no parameters of its own.
                deployment["recovery_action"] = {"restart": {}}
            else:
                raise ValueError(
                    f"Component '{component_name}': unsupported recovery_action {list(ra.keys())}."
                )

        component["deployment_config"] = deployment
        out["components"].append(component)

    out["run_targets"] = []
    for rt_name, rt_config in config["run_targets"].items():
        rt = {
            "name": rt_name,
            "transition_timeout_ms": rt_config.get("transition_timeout_ms", 3000),
            "recovery_action": {
                "run_target": rt_config.get("recovery_action", {})
                .get("switch_run_target", {})
                .get("run_target", "fallback_run_target")
            },
        }
        if "depends_on" in rt_config and rt_config["depends_on"]:
            rt["depends_on"] = rt_config["depends_on"]
        out["run_targets"].append(rt)

    launch_manager = config["launch_manager"]
    out["initial_run_target"] = launch_manager["initial_run_target"]

    fallback = launch_manager.get("fallback_run_target", {})
    fb_out = {}
    if "transition_timeout_ms" in fallback:
        fb_out["transition_timeout_ms"] = fallback["transition_timeout_ms"]
    if "depends_on" in fallback and fallback["depends_on"]:
        fb_out["depends_on"] = fallback["depends_on"]
    out["fallback_run_target"] = fb_out

    alive_supervision = launch_manager.get("alive_supervision", {})
    out["alive_supervision"] = {
        "evaluation_cycle_ms": alive_supervision.get("evaluation_cycle_ms", 500),
        "enabled": alive_supervision.get("enabled", True),
    }

    out["worker_threads"] = launch_manager.get("worker_threads", 16)

    out_filename = output_filename(input_filename)
    with open(os.path.join(output_dir, out_filename), "w") as f:
        json.dump(out, f, indent=4)
        f.write("\n")


def check_cyclic_dependencies(config):
    """
    Checks for cyclic dependencies between Run Targets and components.
    Raises ValueError if a cyclic dependency is found.
    """

    def format_dependency_path(path, cycle_target):
        """Format a dependency resolution path for display, highlighting the cycle."""
        return " -> ".join(path + [cycle_target])

    def get_process_dependencies(
        run_target, ancestors_run_targets=None, ancestors_components=None
    ):
        """
        Resolve all component dependencies for the given Run Target.

        ancestors_run_targets and ancestors_components track the current
        recursion path to detect cyclic dependencies without rejecting
        legitimate diamond-shaped dependency trees.
        """
        if ancestors_run_targets is None:
            ancestors_run_targets = []
        if ancestors_components is None:
            ancestors_components = []

        out = []
        if "depends_on" not in run_target:
            return out

        for dependency_name in run_target["depends_on"]:
            if dependency_name in config["components"]:
                if dependency_name in ancestors_components:
                    path = format_dependency_path(ancestors_components, dependency_name)
                    raise ValueError(
                        f"Cyclic dependency detected: component '{dependency_name}' "
                        f"has already been visited.\n  Path: {path}"
                    )
                ancestors_components.append(dependency_name)
                out.append(dependency_name)

                component_props = config["components"][dependency_name][
                    "component_properties"
                ]
                if "depends_on" in component_props:
                    # All dependencies must be components, since components can't depend on Run Targets
                    for dep in component_props["depends_on"]:
                        if dep not in config["components"]:
                            raise ValueError(
                                f"Component '{dependency_name}' depends on unknown component '{dep}'."
                            )
                        if dep in ancestors_components:
                            path = format_dependency_path(ancestors_components, dep)
                            raise ValueError(
                                f"Cyclic dependency detected: component '{dependency_name}' "
                                f"depends on already visited component '{dep}'.\n  Path: {path}"
                            )
                        ancestors_components.append(dep)
                        out.append(dep)
                        out += get_process_dependencies(
                            config["components"][dep]["component_properties"],
                            ancestors_run_targets=ancestors_run_targets,
                            ancestors_components=ancestors_components,
                        )
                        ancestors_components.pop()

                ancestors_components.pop()
            else:
                # If the dependency is not a component, it must be a Run Target
                if dependency_name not in config["run_targets"]:
                    raise ValueError(
                        f"Run Target depends on unknown Run Target or component '{dependency_name}'."
                    )
                if dependency_name in ancestors_run_targets:
                    path = format_dependency_path(
                        ancestors_run_targets, dependency_name
                    )
                    raise ValueError(
                        f"Cyclic dependency detected: Run Target '{dependency_name}' "
                        f"has already been visited.\n  Path: {path}"
                    )
                ancestors_run_targets.append(dependency_name)
                out += get_process_dependencies(
                    config["run_targets"][dependency_name],
                    ancestors_run_targets=ancestors_run_targets,
                    ancestors_components=ancestors_components,
                )
                ancestors_run_targets.pop()
        return list(set(out))  # Remove duplicates

    for run_target in config["run_targets"].values():
        get_process_dependencies(run_target)

    if fallback := config.get("launch_manager", {}).get("fallback_run_target", {}):
        get_process_dependencies(fallback)


def custom_validations(config):
    success = True

    for component_name, component_config in config["components"].items():
        component_properties = component_config.get("component_properties", {})

        ready_condition = component_properties.get("ready_condition", {})

        # The schema enforces this as well, but it is only checked if jsonschema is installed
        if len(ready_condition) > 1:
            report_error(
                f"Component '{component_name}': ready_condition must configure exactly one of "
                f"{', '.join(sorted(ready_condition))}."
            )
            success = False

        # Validate that the delay ends before the ready timeout, which also counts from process creation
        delay_ms = ready_condition.get("delay", {}).get("delay_ms")
        ready_timeout_ms = component_config.get("deployment_config", {}).get(
            "ready_timeout_ms"
        )
        if (
            delay_ms is not None
            and ready_timeout_ms is not None
            and delay_ms >= ready_timeout_ms
        ):
            report_error(
                f"Component '{component_name}': ready_condition delay_ms ({delay_ms}) must be less than "
                f"ready_timeout_ms ({ready_timeout_ms})."
            )
            success = False

        # Supervision is only defined for processes which report to the Launch Manager
        alive_supervision = component_properties.get("alive_supervision", {})
        if (
            alive_supervision.get("enabled", False)
            and "running_reported" not in ready_condition
        ):
            report_error(
                f"Component '{component_name}': alive_supervision is enabled, which requires the "
                "ready_condition running_reported."
            )
            success = False

    if "fallback_run_target" in config["run_targets"]:
        report_error(
            'RunTarget name "fallback_run_target" is reserved, please choose a different name.'
        )
        success = False

    # Components and RunTargets share a single namespace when dependencies are resolved,
    # so a name used by both is ambiguous.
    colliding_names = set(config["components"]) & set(config["run_targets"])
    if colliding_names:
        report_error(
            "The following names are used for both a Component and a RunTarget, "
            f"please choose different names: {', '.join(sorted(colliding_names))}."
        )
        success = False

    # Check that for any switch_run_target recovery action, the run_target is set to "fallback_run_target"
    for run_target_name, run_target in config["run_targets"].items():
        recovery_target_name = (
            run_target.get("recovery_action", {})
            .get("switch_run_target", {})
            .get("run_target", "fallback_run_target")
        )
        if recovery_target_name != "fallback_run_target":
            report_error(
                f"RunTarget '{run_target_name}': for any switch_run_target recovery action, the recovery RunTarget must be set to \"fallback_run_target\"."
            )
            success = False

    for component_name, component_config in config["components"].items():
        recovery_target_name = (
            component_config.get("deployment_config", {})
            .get("recovery_action", {})
            .get("switch_run_target", {})
            .get("run_target", "fallback_run_target")
        )
        if recovery_target_name != "fallback_run_target":
            report_error(
                f"Component '{component_name}': for any switch_run_target recovery action, the recovery RunTarget must be set to \"fallback_run_target\"."
            )
            success = False

    try:
        check_cyclic_dependencies(config)
    except ValueError as e:
        report_error(str(e))
        success = False

    return success


def custom_validations_before_defaults(config):
    """
    Apply custom validation of config, before the defaults have been applied.

    The rules about the kind of component only check what the component sets itself, as defaults
    which don't apply to its kind are ignored.
    """

    # We can only validate components if they have been provided
    if config.get("components") is None:
        return True

    success = True
    default_alive_supervision = (
        config.get("defaults", {})
        .get("component_properties", {})
        .get("alive_supervision", {})
    )

    for component_name, component_config in config["components"].items():
        component_properties = component_config.get("component_properties", {})
        deployment_config = component_config.get("deployment_config", {})
        ready_condition = component_properties.get("ready_condition", {})

        if not has_process(component_properties):
            for key in process_ready_conditions:
                if key in ready_condition:
                    report_error(
                        f"Component '{component_name}': ready_condition {key} requires binary_name."
                    )
                    success = False
            for key, condition in ready_condition.items():
                if isinstance(condition, dict) and "clean_exit_allowed" in condition:
                    report_error(
                        f"Component '{component_name}': ready_condition {key} clean_exit_allowed "
                        "requires binary_name."
                    )
                    success = False
            for key in process_only_component_properties:
                if key != "ready_condition" and key in component_properties:
                    report_error(
                        f"Component '{component_name}': component_properties.{key} requires binary_name."
                    )
                    success = False
            for key in process_only_deployment_config:
                if key in deployment_config:
                    report_error(
                        f"Component '{component_name}': deployment_config.{key} requires binary_name."
                    )
                    success = False
            continue

        # Users who tune supervision parameters usually expect the supervision to be on
        own_alive_supervision = component_properties.get("alive_supervision", {})
        enabled = own_alive_supervision.get(
            "enabled", default_alive_supervision.get("enabled", False)
        )
        if any(key != "enabled" for key in own_alive_supervision) and not enabled:
            report_warning(
                f"Component '{component_name}': alive_supervision parameters are configured, but "
                "alive_supervision is not enabled. The parameters will have no effect."
            )

        # Warn if shutdown_timeout is set with a process_exited ready condition
        if (
            "process_exited" in ready_condition
            and "shutdown_timeout_ms" in deployment_config
        ):
            report_warning(
                f"Component '{component_name}': 'shutdown_timeout_ms' has been configured with a process_exited ready condition. The configured 'shutdown_timeout_ms' will have no effect."
            )

    return success


def check_validation_dependency():
    try:
        import jsonschema
    except ImportError:
        print(
            'jsonschema library is not installed. Please install it with "pip install jsonschema" to enable schema validation.'
        )
        return False
    return True


def schema_validation(json_input, schema, config_path=None, schema_path=None):
    try:
        from jsonschema import validate, ValidationError

        validate(json_input, schema)
        print("Schema Validation successful")
        return True
    except ValidationError as err:
        path = " -> ".join(str(p) for p in err.absolute_path)
        location = f" (at: {path})" if path else ""
        config_info = f"Validated Config: {config_path}" if config_path else ""
        schema_info = f"Schema File: {schema_path}" if schema_path else ""
        print(
            f"Error: Schema validation failed{location}: {err.message}\n{config_info}\n{schema_info}",
            file=sys.stderr,
        )
        return False


# Possible exit codes returned from this script
SUCCESS = 0
SCHEMA_VALIDATION_DEPENDENCY_ERROR = 1
SCHEMA_VALIDATION_FAILURE = 2
CUSTOM_VALIDATION_FAILURE = 3


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("filename", help="The launch_manager configuration file")
    parser.add_argument(
        "--output-dir", "-o", default=".", help="Output directory for generated files"
    )
    parser.add_argument(
        "--validate",
        default=False,
        action="store_true",
        help="Only validate the provided configuration file against the schema and exit.",
    )
    parser.add_argument("--schema", help="Path to the JSON schema file for validation")
    args = parser.parse_args()

    input_config = load_json_file(args.filename)

    if args.schema:
        # User asked for validation explicitly, but the dependency is not installed, we should exit with an error
        if args.validate and not check_validation_dependency():
            exit(SCHEMA_VALIDATION_DEPENDENCY_ERROR)

        # User asked not explicitly for validation, but the dependency is not installed, we should print a warning and continue without validation
        if not check_validation_dependency():
            print(
                'lifecycle_config.py:jsonschema library is not installed. Please install it with "pip install jsonschema" to enable schema validation.'
            )
            print("Schema validation will be skipped.")
        else:
            json_schema = load_json_file(args.schema)
            validation_successful = schema_validation(
                input_config,
                json_schema,
                config_path=args.filename,
                schema_path=args.schema,
            )
            if not validation_successful:
                exit(SCHEMA_VALIDATION_FAILURE)

            if args.validate:
                exit(SUCCESS)
    else:
        print(
            'No schema provided, skipping validation. Provide the path to the json schema with "--schema <path>" to enable validation.'
        )

    if not custom_validations_before_defaults(input_config):
        exit(CUSTOM_VALIDATION_FAILURE)

    preprocessed_config = preprocess_defaults(score_defaults, input_config)
    if not custom_validations(preprocessed_config):
        exit(CUSTOM_VALIDATION_FAILURE)

    try:
        gen_config(
            args.output_dir,
            preprocessed_config,
            args.filename,
        )
    except ValueError as e:
        print(f"Error during configuration generation: {e}", file=sys.stderr)
        exit(CUSTOM_VALIDATION_FAILURE)

    return SUCCESS


if __name__ == "__main__":
    exit(main())
