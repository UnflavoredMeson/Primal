#!/usr/bin/env python3
# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.

from __future__ import annotations

import argparse
import os
import re
import sys
from pathlib import Path


SOURCE_ROOTS = ("Engine", "Editor", "ShaderCompiler", "EngineTest", "GraphicsTests", "PrimalEditor", "ContentTools", "Tools", "UnitTests")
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
LOGGER_IMPLEMENTATION = "Engine/Core/Log.cpp"

COMMENTS_AND_LITERALS = re.compile(
    r'''(?:u8|u|U|L)?R"(?P<delimiter>[^ ()\\\t\r\n]{0,16})\(.*?\)(?P=delimiter)"'''
    r'''|(?:u8|u|U|L)?(?:"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*')'''
    r'''|//[^\n]*|/\*.*?\*/''',
    re.DOTALL,
)
DIRECT_OUTPUT_PATTERNS = (
    (
        "printf/fprintf",
        re.compile(
            r"(?<![\w.>])(?:std\s*::\s*)?"
            r"(?:printf|fprintf|vprintf|vfprintf|puts|putchar|fputs|fputc|putc|fwrite|perror)\s*\("
        ),
    ),
    ("std::cout/cerr/clog", re.compile(r"\bstd\s*::\s*(?:cout|cerr|clog|wcout|wcerr|wclog)\b")),
    ("std::print/println", re.compile(r"\bstd\s*::\s*(?:print|println)\s*\(")),
    ("OutputDebugString", re.compile(r"(?<![\w.])(?:::)?OutputDebugString(?:A|W)?\s*\(")),
    ("WriteConsole", re.compile(r"(?<![\w.])(?:::)?WriteConsole(?:A|W)?\s*\(")),
)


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
                if name.casefold() not in EXCLUDED_DIRECTORIES
            )
            for filename in filenames:
                path = Path(directory) / filename
                if path.suffix.lower() not in SOURCE_EXTENSIONS:
                    continue
                source_files.append(path.relative_to(repo_root).as_posix())

    return sorted(source_files)


def _mask_comments_and_literals(source: str) -> str:
    return COMMENTS_AND_LITERALS.sub(
        lambda match: re.sub(r"[^\n]", " ", match.group()),
        source,
    )


def find_direct_output_calls(source_path: str, source: str) -> list[tuple[int, str]]:
    if Path(source_path).as_posix() == LOGGER_IMPLEMENTATION:
        return []

    code = _mask_comments_and_literals(source)
    findings = []
    for name, pattern in DIRECT_OUTPUT_PATTERNS:
        findings.extend(
            (code.count("\n", 0, match.start()) + 1, name)
            for match in pattern.finditer(code)
        )
    return sorted(findings)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Reject direct console output in project C/C++ sources.")
    parser.add_argument("repo_root", nargs="?", type=Path, default=Path.cwd())
    arguments = parser.parse_args(argv)

    repo_root = arguments.repo_root.resolve()
    sources = discover_sources(repo_root)
    findings = []
    for source in sources:
        contents = (repo_root / source).read_text(encoding="utf-8", errors="replace")
        findings.extend(
            (source, line, name)
            for line, name in find_direct_output_calls(source, contents)
        )

    for source, line, name in findings:
        print(f"{source}:{line}: direct output via {name}; use primal::log")
    print(f"{len(sources)} files, {len(findings)} direct output call(s)")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())