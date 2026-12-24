#!/usr/bin/env python3
# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.

from __future__ import annotations

import argparse
import os
import re
import sys
from pathlib import Path


SOURCE_ROOTS = ("Engine", "Editor", "ShaderCompiler", "EngineMain", "EngineTest", "PrimalEditor", "ContentTools", "UnitTests")
SOURCE_EXTENSIONS = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx"}
EXCLUDED_DIRECTORIES = {
    ".git",
    "build",
    "bin",
    "obj",
    "x64",
    "thirdparty",
    "third_party",
    "third-party",
    "vendor",
}

DIRECTXMATH_NAMES = re.compile(r"\b(?:[FCGH]XM(?:VECTOR|MATRIX)|XM(?!L\b)(?:[A-Z]|_[A-Z])\w*|DirectXMath\w*\.h)\b")
DIRECTX_NAMESPACE = re.compile(r"\bDirectX\s*::|\busing\s+namespace\s+DirectX\b")
DIRECTXTEX_INCLUDE = re.compile(r'#\s*include\s*[<"]DirectXTex\.h[>"]')
MATH_LIBRARY_HEADER = re.compile(r"^Engine/Utilities/Math[^/]*\.h$")
INTERNAL_MATH_INCLUDE = re.compile(r'#\s*include\s*[<"][^">]*MathSimd\.h[>"]')


def find_math_usages(source_path: str, source: str) -> list[tuple[int, str]]:
    path = Path(source_path).as_posix()
    if MATH_LIBRARY_HEADER.fullmatch(path):
        return []

    directxtex = any(DIRECTXTEX_INCLUDE.search(line) for line in source.splitlines())
    game_facing = path.startswith(("Engine/EngineAPI/", "EngineTest/"))
    findings = []
    for number, line in enumerate(source.splitlines(), 1):
        match = DIRECTXMATH_NAMES.search(line)
        if match is None and not directxtex:
            match = DIRECTX_NAMESPACE.search(line)
        if match:
            findings.append((number, match.group(0)))
        elif game_facing and INTERNAL_MATH_INCLUDE.search(line):
            findings.append((number, "MathSimd.h include in game-facing source"))
    return findings


def discover_sources(repo_root: Path) -> list[str]:
    source_files = []
    for source_root in SOURCE_ROOTS:
        root = repo_root / source_root
        if not root.is_dir():
            continue

        for directory, subdirectories, filenames in os.walk(root):
            subdirectories[:] = sorted(
                name for name in subdirectories
                if name.casefold() not in EXCLUDED_DIRECTORIES
            )
            for filename in filenames:
                path = Path(directory) / filename
                if path.suffix.lower() in SOURCE_EXTENSIONS:
                    source_files.append(path.relative_to(repo_root).as_posix())
    return sorted(source_files)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Reject DirectXMath outside Engine/Utilities/Math*.h.")
    parser.add_argument("repo_root", nargs="?", type=Path, default=Path.cwd())
    repo_root = parser.parse_args(argv).repo_root.resolve()

    findings = []
    sources = discover_sources(repo_root)
    for source_path in sources:
        source = (repo_root / source_path).read_text(encoding="utf-8", errors="replace")
        findings.extend(
            (source_path, line, name)
            for line, name in find_math_usages(source_path, source)
        )

    for source_path, line, name in findings:
        print(f"{source_path}:{line}: math boundary violation: {name}")
    if findings:
        print(f"\n{len(findings)} DirectXMath use(s) found; use the primal::math abstraction instead.")
        return 1
    print(f"{len(sources)} files scanned; DirectXMath is confined to the math library.")
    return 0


if __name__ == "__main__":
    sys.exit(main())