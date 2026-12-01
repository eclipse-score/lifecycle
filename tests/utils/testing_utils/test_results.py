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
import logging
import re
from fnmatch import fnmatch
from pathlib import Path
from dataclasses import dataclass
from typing import Iterable, Sequence, Set, Union
from xml.etree import ElementTree

import pytest

logger = logging.getLogger(__name__)


def download_xml_results(
    target, remote_dirs: Union[Path, str, Sequence[Union[Path, str]]], local_dir: Path
):
    """Glob all .xml files in each of `remote_dirs`, download them to `local_dir`,
    and delete them from the remote.

    `remote_dirs` may be a single directory or an iterable of directories. Each
    directory is searched at most once, even if listed multiple times.
    """
    if isinstance(remote_dirs, (str, Path)):
        remote_dirs = [remote_dirs]

    seen: Set[str] = set()
    for remote_dir in remote_dirs:
        remote_dir = str(remote_dir)
        if remote_dir in seen:
            continue
        seen.add(remote_dir)

        res, stdout = target.execute(f"ls {remote_dir}/*.xml 2>/dev/null")
        if res != 0:
            continue
        remote_xml_files = stdout.decode().strip().splitlines()
        for remote_path in remote_xml_files:
            remote_path = remote_path.strip()
            if not remote_path:
                continue
            xml_name = Path(remote_path).name
            try:
                target.download(remote_path, str(local_dir / xml_name))
                target.execute(f"rm {remote_path}")
            except Exception:
                pass


def get_failing_files(path: Path):
    """Collects all produced xml files and returns that set as well as the subset of failing files"""
    failing_files = set()
    all_files = set()
    for file in path.glob("*.xml"):
        test_suites = ElementTree.parse(str(file)).getroot()
        failures = int(test_suites.attrib["failures"])
        errors = int(test_suites.attrib["errors"])

        if failures > 0 or errors > 0:
            failing_files.add(file.name)
        all_files.add(file.name)

    return all_files, failing_files


def get_testcase_property(path: Path, name: str) -> str:
    """Returns the value of the `name` property recorded on the first testcase of the
    given xml result file. gtest emits properties recorded via RecordProperty as
    `<property name=... value=.../>` elements nested in the `<testcase>`."""
    root = ElementTree.parse(str(path)).getroot()
    prop = root.find(f".//testcase/properties/property[@name='{name}']")
    assert prop is not None, f"Property '{name}' not found in {path.name}"
    return prop.get("value")


@dataclass(frozen=True)
class SecpolResults:
    """Files written by `download_secpol_results` from /dev/secpolgenerate on the target."""

    UnusedPolicies: Path
    ErrorPolicies: Path
    LMPolicies: Path


def _extract_type_rules(policy: str, type_name: str) -> str:
    """Returns the rules of `type_name` (and types derived from it) from a generated policy."""
    out = []
    in_section = False
    for line in policy.splitlines():
        if line.startswith("# === "):
            in_section = line.startswith(f"# === Rules for type {type_name}")
        if in_section:
            out.append(line)
        elif re.match(rf"(type|derive_type)\s+(\S+\s+)*{re.escape(type_name)}\b", line):
            out.append(line)
    return "\n".join(out) + "\n" if out else ""


def download_secpol_results(target, local_dir: Path, type_name: str) -> SecpolResults:
    """Reads the policy generated so far by secpolgenerate from the target.

    secpolgenerate creates the files' content while they are read, so they must be read
    with cat (not scp). The rules of `type_name` are split out of the full policy.
    """
    local_dir.mkdir(parents=True, exist_ok=True)
    contents = {}
    for name in ("policy", "unused", "errors"):
        res, output = target.execute(f"cat /dev/secpolgenerate/{name}")
        assert res == 0, f"Couldn't read /dev/secpolgenerate/{name}: {output}"
        contents[name] = output.decode(errors="replace")

    unused = local_dir / "unused.txt"
    errors = local_dir / "errors.txt"
    lm = local_dir / f"policy_{type_name}.txt"
    unused.write_text(contents["unused"])
    errors.write_text(contents["errors"])
    lm.write_text(_extract_type_rules(contents["policy"], type_name))
    return SecpolResults(UnusedPolicies=unused, ErrorPolicies=errors, LMPolicies=lm)


def _strip_comments(text: str) -> str:
    return "\n".join(line.split("#", 1)[0] for line in text.splitlines())


def _parse_rules(text: str, type_name: str):
    """Returns (attach_paths, abilities) the policy text grants to `type_name`.

    abilities maps an ability name to None (unranged) or to a set of range strings,
    e.g. {"setuid": {"0", "666"}, "priority": {"0-253"}}.
    """
    text = _strip_comments(text)
    paths = set()
    abilities = {}

    for body in re.findall(rf"allow_attach\s+{re.escape(type_name)}\s*\{{([^}}]*)\}}", text):
        paths.update(body.split())
    for path in re.findall(rf"allow_attach\s+{re.escape(type_name)}\s+([^\s{{;]+)\s*;", text):
        paths.add(path)

    for body in re.findall(rf"allow\s+{re.escape(type_name)}\s+self:ability\s*\{{([^}}]*)\}}", text):
        for item in body.split():
            name, _, ranges = item.partition(":")
            if not ranges:
                abilities[name] = None
            elif abilities.get(name, set()) is not None:
                abilities.setdefault(name, set()).update(ranges.split(","))
    return paths, abilities


def _range_covers(expected_ranges: Set[str], wanted: str) -> bool:
    """True if the single range `wanted` ("5", "0-253", a type name) lies in `expected_ranges`."""

    def bounds(r):
        lo, _, hi = r.partition("-")
        if lo.isdigit() and (not _ or hi.isdigit()):
            return int(lo), int(hi) if hi else int(lo)
        return None

    w = bounds(wanted)
    for e in expected_ranges:
        b = bounds(e)
        if w is None or b is None:
            if e == wanted:
                return True
        elif b[0] <= w[0] and w[1] <= b[1]:
            return True
    return False


def check_secpol_results(expected_path: Path, generated_policies: SecpolResults) -> bool:
    """Checks that the policy in `expected_path` covers everything the launch manager used.

    Every path the generated launch manager policy attaches to and every ability it uses must
    be allowed by the expected policy (paths may use `*` wildcards, abilities ranges). Rules the
    expected policy has beyond that are fine. Errors and unused rules reported by
    secpolgenerate are logged only.
    """
    type_name = re.match(r"policy_(.+)\.txt", generated_policies.LMPolicies.name).group(1)
    expected_paths, expected_abilities = _parse_rules(expected_path.read_text(), type_name)
    paths, abilities = _parse_rules(generated_policies.LMPolicies.read_text(), type_name)

    missing = []
    for path in sorted(paths):
        if not any(fnmatch(path, pattern.replace("…", "*")) for pattern in expected_paths):
            missing.append(f"allow_attach {type_name} {path}")
    for name, ranges in sorted(abilities.items()):
        if name not in expected_abilities:
            missing.append(f"ability {name}" + (f":{','.join(sorted(ranges))}" if ranges else ""))
        elif ranges is None:
            if expected_abilities[name] is not None:
                missing.append(f"ability {name} (unranged)")
        elif expected_abilities[name] is not None:
            for r in sorted(ranges):
                if not _range_covers(expected_abilities[name], r):
                    missing.append(f"ability {name}:{r}")

    for label, path in (("errors", generated_policies.ErrorPolicies), ("unused", generated_policies.UnusedPolicies)):
        lines = [l for l in path.read_text().splitlines() if l.strip() and not l.startswith("#")]
        if lines:
            logger.warning("secpolgenerate %s:\n%s", label, "\n".join(lines))

    for rule in missing:
        logger.error("Not allowed by %s: %s", expected_path, rule)
    return not missing


@pytest.fixture
def assert_test_results(request, target, remote_test_dir, test_output_dir):
    """Returns a callable that downloads XML results and asserts the expected
    count with no failures.
    Takes `target`, `remote_test_dir`, and `test_output_dir` from fixtures automatically.

    When the test runs with --secpolgenerate and --score-expected-secpol, it also checks
    that the expected policy covers what the launch manager used (see check_secpol_results).

    By default only `remote_test_dir` is searched for XML result files. Tests
    that configure processes with a different working directory can pass
    `additional_search_dirs` so those locations are searched as well.

    Usage::

        def test_foo(assert_test_results, ...):
            ...
            assert_test_results({"foo.xml"})
            assert_test_results({"foo.xml"}, additional_search_dirs=["/tmp"])
    """

    def _assert(
        expected_xml_files: Set[str],
        additional_search_dirs: Iterable[Union[Path, str]] = (),
    ):
        # Show the error as coming from the call in the test rather than here
        __tracebackhide__ = True
        search_dirs = [remote_test_dir, *additional_search_dirs]
        download_xml_results(target, search_dirs, test_output_dir)
        all_files, failing_files = get_failing_files(test_output_dir)
        assert all_files == expected_xml_files, (  # Set equality
            f"Didn't find the expected files, found: {all_files}"
        )
        assert len(failing_files) == 0, f"Found failures in files {failing_files}"

        expected_secpol = request.config.getoption("--score-expected-secpol", default=None)
        if expected_secpol and request.config.getoption("--secpolgenerate", default=False):
            results = download_secpol_results(
                target,
                test_output_dir / "secpolgenerate_check",
                request.config.getoption("--secpolgenerate-type"),
            )
            assert check_secpol_results(Path(expected_secpol), results), (
                f"The launch manager used rules that {expected_secpol} does not allow, see the log "
                f"and {results.LMPolicies}"
            )

    return _assert
