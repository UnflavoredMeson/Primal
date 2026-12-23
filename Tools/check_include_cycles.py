#!/usr/bin/env python3
# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.

from __future__ import annotations

import argparse
import os
import re
import sys
from pathlib import Path


SOURCE_ROOTS = ("Engine", "ShaderCompiler", "EngineTest", "GraphicsTests", "UnitTests", "ContentTools")
SOURCE_EXTENSIONS = {".h", ".cpp", ".hlsli"}
PROJECT_INCLUDE_DIRS = {
    "Engine": (Path("Engine"), Path("Engine/Common")),
    "ShaderCompiler": (Path("Engine"), Path("Engine/Common")),
    "EngineTest": (Path("Engine/Common"), Path("Engine")),
    "GraphicsTests": (
        Path("Engine"),
        Path("Engine/Common"),
        Path("ShaderCompiler"),
        Path("UnitTests"),
    ),
    "ContentTools": (
        Path("Engine"),
        Path("Engine/Common"),
        Path("ContentTools/x64/Compiled"),
    ),
}
INCLUDE_PATTERN = re.compile(r'^\s*#\s*include\s*"([^"\n]+)"', re.MULTILINE)
THIRD_PARTY_NAMES = {"thirdparty", "third_party", "third-party"}


def is_third_party(path: Path) -> bool:
    return any(part.casefold() in THIRD_PARTY_NAMES for part in path.parts)


def discover_sources(repo_root: Path | str) -> list[str]:
    repo_root = Path(repo_root).resolve()
    source_files = []

    for source_root in SOURCE_ROOTS:
        root = repo_root / source_root
        if not root.is_dir():
            continue

        for directory, subdirectories, filenames in os.walk(root):
            subdirectories[:] = sorted(
                name for name in subdirectories
                if name.casefold() not in THIRD_PARTY_NAMES
            )
            for filename in filenames:
                path = Path(directory) / filename
                if path.suffix.lower() not in SOURCE_EXTENSIONS:
                    continue
                relative_path = path.relative_to(repo_root)
                if not is_third_party(relative_path):
                    source_files.append(relative_path.as_posix())

    return sorted(source_files)


def resolve_include(source: str, include: str, source_files: set[str]) -> str | None:
    source_path = Path(source)
    include_path = Path(include.replace("\\", "/"))
    project_include_dirs = PROJECT_INCLUDE_DIRS.get(source_path.parts[0], ())

    for base in (source_path.parent, *project_include_dirs):
        candidate = Path(os.path.normpath(base / include_path)).as_posix()
        if candidate in source_files:
            return candidate

    return None


def build_graph(repo_root: Path | str) -> dict[str, list[str]]:
    repo_root = Path(repo_root).resolve()
    source_files = discover_sources(repo_root)
    known_files = set(source_files)
    graph = {}

    for source in source_files:
        contents = (repo_root / source).read_text(encoding="utf-8", errors="replace")
        dependencies = {
            resolved
            for include in INCLUDE_PATTERN.findall(contents)
            if (resolved := resolve_include(source, include, known_files)) is not None
        }
        graph[source] = sorted(dependencies)

    return graph


def find_cycles(graph: dict[str, list[str]]) -> list[list[str]]:
    cycles = []
    state = {}
    stack = []

    def visit(source: str) -> None:
        state[source] = 1
        stack.append(source)
        for dependency in sorted(graph.get(source, [])):
            if state.get(dependency) == 1:
                cycles.append(stack[stack.index(dependency):] + [dependency])
            elif dependency not in state:
                visit(dependency)
        stack.pop()
        state[source] = 2

    for source in sorted(graph):
        if source not in state:
            visit(source)

    return cycles


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Report include cycles in project-owned source files.")
    parser.add_argument("repo_root", nargs="?", type=Path, default=Path.cwd())
    arguments = parser.parse_args(argv)

    graph = build_graph(arguments.repo_root)
    cycles = find_cycles(graph)
    for cycle in cycles:
        print("include cycle: " + " -> ".join(cycle))
    print(f"{len(graph)} files, {len(cycles)} include cycle(s)")
    return 1 if cycles else 0


if __name__ == "__main__":
    sys.exit(main())