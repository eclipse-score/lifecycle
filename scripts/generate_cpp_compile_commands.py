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

"""Generate a compile_commands.json that clangd and clang-tidy can use.

Builds the compile outputs, runs bazel-compile-commands and then rewrites its output so that it keeps
working when later builds use other toolchains or configurations:

* All paths are absolute. Bazel's execroot/external directory only links the
  toolchains used by the most recent build, so relative paths break as soon as
  another toolchain is used. We point at the (stable) output_base/external.
* Exactly one entry is kept per source file. The same file is usually compiled
  several times (plain, test/mock injection transitions, host tools). We pick
  the plain target configuration, and only fall back to the others when a file
  has no plain entry (e.g. unit tests built only with the mock injection).
* Headers get their own entry, copied from a source file that includes them
  (found through the dependency files Bazel writes next to each object file).
  Without this, header-only targets such as test mocks have no entry and clangd
  guesses flags from a neighbouring file, which misses e.g. the gmock paths.
* Compiler warning flags and other GCC-only flags are removed. clangd has its
  own diagnostics, and -Werror would turn every unknown flag into an error.
"""

import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(
    os.environ.get("BUILD_WORKSPACE_DIRECTORY")
    or Path(__file__).resolve().parent.parent
)

EXTERNAL_PREFIX = re.compile(r"(?<![\w/.+-])external/")
BAZEL_OUT_CONFIG = re.compile(r"bazel-out/([^/]+)/bin")

DROPPED_FLAGS = {
    "-no-canonical-prefixes",
    "-fno-canonical-system-headers",
    "-fdiagnostics-color=always",
    "-MD",
}
DROPPED_FLAGS_WITH_VALUE = {"-o", "-MF"}
DROPPED_PREFIXES = (
    "-W",
    "-frandom-seed=",
    "-D__DATE__",
    "-D__TIME__",
    "-D__TIMESTAMP__",
)
INCLUDE_PREFIXES = ("-I", "-isystem", "-iquote")
HEADER_SUFFIXES = {".h", ".hpp", ".hh", ".hxx", ".inc"}
DEPENDENCY_FILE_TOKEN = re.compile(r"(?:\\ |[^\s])+")


def build_compile_outputs(config: str, targets: list[str]) -> None:
    # Compiling (without linking) creates the generated headers, virtual include
    # directories and dependency files that the database refers to.
    subprocess.run(
        [
            "bazel",
            "build",
            f"--config={config}",
            "--keep_going",
            "--output_groups=compilation_outputs",
            *targets,
        ],
        cwd=REPO_ROOT,
        check=True,
    )


def generate_raw_database(config: str, targets: list[str], output: Path) -> None:
    subprocess.run(
        [
            "bazel-compile-commands",
            f"--config={config}",
            "-o",
            str(output),
            "--targets",
            *targets,
        ],
        cwd=REPO_ROOT,
        check=True,
    )


def absolute_path(path: str, execroot: Path) -> str:
    if path.startswith("/"):
        return path
    if path == ".":
        return str(REPO_ROOT)
    return str(execroot / path)


def clean_arguments(
    arguments: list[str], output_base: Path, execroot: Path
) -> list[str]:
    external_dir = f"{output_base}/external/"
    cleaned: list[str] = []
    skip_next = False
    previous_is_include_flag = False
    for arg in arguments:
        if skip_next:
            skip_next = False
            continue
        if (
            arg in DROPPED_FLAGS
            or arg.startswith(DROPPED_PREFIXES)
            or arg.startswith("-z ")
        ):
            continue
        if arg in DROPPED_FLAGS_WITH_VALUE or arg == "-z":
            skip_next = True
            continue

        arg = EXTERNAL_PREFIX.sub(external_dir, arg)
        if previous_is_include_flag:
            arg = absolute_path(arg, execroot)
        else:
            for prefix in INCLUDE_PREFIXES:
                if arg.startswith(prefix) and len(arg) > len(prefix):
                    arg = prefix + absolute_path(arg[len(prefix) :], execroot)
                    break
        previous_is_include_flag = arg in INCLUDE_PREFIXES
        cleaned.append(arg)
    return cleaned


def absolute_source_path(file: str, output_base: Path, execroot: Path) -> str:
    if file.startswith("/"):
        return file
    if file.startswith("external/"):
        return str(output_base / file)
    if file.startswith("bazel-out/"):
        return str(execroot / file)
    return str(REPO_ROOT / file)


def output_config(arguments: list[str]) -> str:
    for arg in arguments:
        match = BAZEL_OUT_CONFIG.search(arg)
        if match:
            return match.group(1)
    return ""


def preference(entry: dict) -> tuple[int, int, int]:
    arguments = entry["arguments"]
    config = output_config(arguments)
    missing_include_dirs = sum(
        1
        for i, arg in enumerate(arguments[:-1])
        if arg == "-iquote" and not Path(arguments[i + 1]).exists()
    ) + sum(
        1 for arg in arguments if arg.startswith("-I") and not Path(arg[2:]).exists()
    )
    return ("-exec" in config, "-ST-" in config, missing_include_dirs)


def dependency_file(arguments: list[str], execroot: Path) -> Path | None:
    if "-MF" not in arguments:
        return None
    return execroot / arguments[arguments.index("-MF") + 1]


def repo_headers_used_by(dependency_file: Path, execroot: Path) -> list[str]:
    if not dependency_file.exists():
        return []
    text = dependency_file.read_text(encoding="utf-8").replace("\\\n", " ")
    dependencies = [
        token.replace("\\ ", " ") for token in DEPENDENCY_FILE_TOKEN.findall(text)[1:]
    ]

    headers = []
    for dependency in dependencies:
        path = Path(os.path.realpath(execroot / dependency))
        if path.suffix in HEADER_SUFFIXES and path.is_relative_to(REPO_ROOT):
            headers.append(str(path))
    return headers


def add_header_entries(
    sources: dict[str, dict], dependency_files: dict[str, Path], execroot: Path
) -> list[dict]:
    headers: dict[str, dict] = {}
    for source in sorted(sources.values(), key=preference):
        for header in repo_headers_used_by(dependency_files[source["file"]], execroot):
            if header in sources or header in headers:
                continue
            arguments = [
                header if arg == source["file"] else arg for arg in source["arguments"]
            ]
            headers[header] = {
                "directory": source["directory"],
                "file": header,
                "arguments": arguments,
            }
    return list(headers.values())


def transform(raw: list[dict]) -> list[dict]:
    execroot = Path(raw[0]["directory"])
    output_base = execroot.parents[1]

    best: dict[str, dict] = {}
    dependency_files: dict[str, Path] = {}
    for entry in raw:
        arguments = entry.get("arguments")
        if not arguments:
            continue
        dependency = dependency_file(arguments, execroot)
        arguments = clean_arguments(arguments, output_base, execroot)

        file = absolute_source_path(entry["file"], output_base, execroot)
        arguments = [file if a == entry["file"] else a for a in arguments]
        candidate = {"directory": str(REPO_ROOT), "file": file, "arguments": arguments}

        current = best.get(file)
        if current is None or preference(candidate) < preference(current):
            best[file] = candidate
            dependency_files[file] = dependency
    sources = {file: entry for file, entry in best.items() if dependency_files[file]}
    return list(best.values()) + add_header_entries(sources, dependency_files, execroot)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument(
        "--config", default="x86_64-linux", help="Bazel --config to generate for"
    )
    parser.add_argument(
        "--targets", nargs="+", default=["//..."], help="Bazel targets to cover"
    )
    parser.add_argument(
        "--no-build",
        action="store_true",
        help="Skip building the compile outputs first",
    )
    parser.add_argument(
        "--input",
        type=Path,
        help="Rewrite this existing database instead of running bazel",
    )
    parser.add_argument(
        "--output", type=Path, default=REPO_ROOT / "compile_commands.json"
    )
    args = parser.parse_args()

    with tempfile.TemporaryDirectory() as tmp:
        raw_path = args.input or Path(tmp) / "raw_compile_commands.json"
        if args.input is None:
            if not args.no_build:
                build_compile_outputs(args.config, args.targets)
            generate_raw_database(args.config, args.targets, raw_path)
        raw = json.loads(raw_path.read_text(encoding="utf-8"))

    database = transform(raw)
    args.output.write_text(json.dumps(database, indent=1), encoding="utf-8")
    print(f"Wrote {len(database)} entries to {args.output}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
