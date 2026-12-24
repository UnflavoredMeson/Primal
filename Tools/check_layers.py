#!/usr/bin/env python3
# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.

from __future__ import annotations

import argparse
import os
import re
import sys
from collections import defaultdict
from pathlib import Path


ENGINE_ROOT = Path("Engine")
ENGINE_INCLUDE_DIRS = (ENGINE_ROOT, ENGINE_ROOT / "Common")
SOURCE_EXTENSIONS = {".cpp", ".h", ".hpp", ".ixx", ".hlsli"}
EXCLUDED_DIRECTORIES = {
    ".git",
    "build",
    "thirdparty",
    "third_party",
    "third-party",
    "vendor",
}
INCLUDE_PATTERN = re.compile(r'^\s*#\s*include\s*([<"])([^">\n]+)[">]', re.MULTILINE)

# Dear ImGui stays in the editor's UI layer (and the programs that test it): the engine and the rest of the editor
# never include it.
IMGUI_INCLUDE_PATTERN = re.compile(r'^\s*#\s*include\s*[<"](?:imgui\w*\.h|ImGuizmo\.h|misc/[^">\n]*imgui[^">\n]*)[">]', re.MULTILINE)
IMGUI_ALLOWED_ROOTS = ("Editor/UI/", "EngineTest/", "GraphicsTests/", "UnitTests/")
# Dear ImGui Test Engine isn't MIT: only the unit tests use it, and only they link EditorUITest, the UI layer built with
# it.
TEST_ENGINE_INCLUDE_PATTERN = re.compile(r'^\s*#\s*include\s*[<"](?:[^">\n]*/)?imgui_(?:te_|capture_tool)[^">\n]*[">]', re.MULTILINE)
# How the build files use it (a comment may name it).
TEST_ENGINE_CMAKE_PATTERN = re.compile(r"^[^#\n]*\bEditorUITest\b", re.MULTILINE)
TEST_ENGINE_MSBUILD_PATTERN = re.compile(r"<ProjectReference\s[^>]*\bEditorUITest\.vcxproj|\$\(PrimalImGuiTestEngineDir\)")
TEST_ENGINE_ALLOWED_ROOT = "UnitTests/"
# These two build it.
TEST_ENGINE_BUILD_FILES = ("Editor/UI/CMakeLists.txt", "Editor/UI/EditorUITest.vcxproj")
IMGUI_CHECKED_ROOTS = (
    "Engine",
    "EngineMain",
    "Editor",
    "ShaderCompiler",
    "ShaderCompilerTool",
    "ContentTools",
    "PrimalImport",
    "ReflectionTool",
    "EngineTest",
    "GraphicsTests",
    "UnitTests",
)

# Every non-App edge below is present in the current include graph. A new edge
# must be reviewed here and given a reason before it can pass the check.
ALLOWED_DEPENDENCIES = {
    "Actors": {
        "Common": "Actors use the engine's shared definitions, IDs, and primitive types.",
        "Components": "Every part owns a game entity with a transform.",
        "ECS": "Prefabs read and write the components of a part by their reflected types.",
        "EngineAPI": "The actor runtime implements the game-facing EngineAPI/Actor.h.",
    },
    "Components": {
        "Common": "Components use the engine's shared definitions, IDs, and primitive types.",
        "Core": "Scripts report lifecycle and game messages through the thread-safe engine logger.",
        "ECS": "Game entities take their IDs and components from the game world.",
        "EngineAPI": "Component implementations provide the game-facing entity and component handles.",
        "Utilities": "Components use engine containers and the internal math implementation.",
    },
    "Content": {
        "Common": "Content uses shared engine definitions, IDs, and primitive types.",
        "Components": "Game loading creates entities and initializes their components.",
        "Core": "Content reports malformed engine shader blobs through the logger.",
        "Graphics": "Shader packs and variant keys name the backend and shader stage enums from Graphics/Renderer.h.",
        "Utilities": "Content uses engine containers, streams, and internal math.",
    },
    "ECS": {
        "Common": "The ECS uses shared definitions, IDs, and primitive types.",
        "EngineAPI": "Reflected ECS components register and resolve through public reflection metadata.",
        "Utilities": "The ECS uses engine containers.",
    },
    "Core": {
        "Common": "The bottom-level core services use shared definitions and platform detection.",
    },
    "EngineAPI": {
        "Common": "The game API uses the public ID and primitive-type headers.",
        "Core": "The public script API routes game messages through the engine logger.",
        "ECS": "Game code reads and writes components through the typed, header-only ECS API.",
        "Utilities": "The game API exposes the approved math and utl::vector headers.",
    },
    "Graphics": {
        "Common": "Renderer code uses shared engine definitions and primitive types.",
        "Components": "Render preparation reads entity and geometry-component state.",
        "Content": "The renderer consumes compiled asset and geometry metadata from Content.",
        "Core": "Graphics reports diagnostics through the bottom-level logger.",
        "ECS": "Render preparation reads the game world and its components to build the light sets and render items.",
        "EngineAPI": "Render preparation consumes the public render components and the game entity handles.",
        "Platform": "Graphics creates and presents through platform windows and surfaces.",
        "Utilities": "Graphics uses engine math, containers, and streams.",
    },
    "Input": {
        "Common": "Input uses shared engine definitions and primitive types.",
        "EngineAPI": "The internal input system implements the game-facing input API.",
    },
    "Platform": {
        "Common": "Platform code uses shared platform detection and primitive types.",
        "Core": "Platform diagnostics use the bottom-level logger.",
        "EngineAPI": "Platform events use the public input-code types.",
        "Input": "Platform backends dispatch events into the input system.",
        "Utilities": "Platform window handles use the reusable free-list utility.",
    },
    "Reflection": {
        "Common": "Reflection type metadata uses the engine's common primitive types and definitions.",
        "Core": "The reflection registry logs duplicate type registrations through the core logger.",
        "EngineAPI": "Reflection implements the public type and field registry API.",
        "Utilities": "Reflection field metadata describes the engine's public math value types.",
    },
    "Utilities": {
        "Common": "Low-level utilities use shared definitions and primitive types.",
    },
}

# The editor's layers, the folders of Editor/, and what each may include besides the engine. Only the UI layer includes
# Dear ImGui (above).
EDITOR_ROOT = Path("Editor")
EDITOR_INCLUDE_DIRS = (EDITOR_ROOT, EDITOR_ROOT / "UI")
EDITOR_ALLOWED_DEPENDENCIES = {
    "Model": set(),
    "UI": set(),
    "Panels": {"Model", "UI"},
    "App": {"Model", "UI", "Panels"},
}

PUBLIC_API_HEADERS = {
    "Engine/Common/CommonDefinitions.h",
    "Engine/Common/Id.h",
    "Engine/Common/PrimitiveTypes.h",
    "Engine/Core/Log.h",
    "Engine/ECS/Ecs.h",
    "Engine/Utilities/Math.h",
    "Engine/Utilities/MathTypes.h",
    "Engine/Utilities/Vector.h",
}


def discover_sources(repo_root: Path | str, folder: Path | str = ENGINE_ROOT) -> list[str]:
    repo_root = Path(repo_root).resolve()
    engine_root = repo_root / folder
    source_files = []
    if not engine_root.is_dir():
        return source_files

    for directory, subdirectories, filenames in os.walk(engine_root):
        subdirectories[:] = sorted(
            name for name in subdirectories if name.casefold() not in EXCLUDED_DIRECTORIES
        )
        for filename in filenames:
            path = Path(directory) / filename
            if path.suffix.lower() not in SOURCE_EXTENSIONS:
                continue
            source_files.append(path.relative_to(repo_root).as_posix())
    return sorted(source_files)


def layer_for(source: str) -> str | None:
    source_path = Path(source)
    if len(source_path.parts) < 3 or source_path.parts[0] != ENGINE_ROOT.as_posix():
        return None

    folder = source_path.parts[1]
    if folder == "Core":
        filename = source_path.name
        if filename in {"Engine.cpp", "EngineWin32.cpp"} or filename.startswith(("Main", "Frame")):
            return "App"
        return "Core"
    return folder


def resolve_include(source: str, include: str, source_files: set[str]) -> str | None:
    source_path = Path(source)
    include_path = Path(include.replace("\\", "/"))
    for base in (source_path.parent, *ENGINE_INCLUDE_DIRS):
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
            for delimiter, include in INCLUDE_PATTERN.findall(contents)
            if delimiter == '"'
            if (resolved := resolve_include(source, include, known_files)) is not None
        }
        graph[source] = sorted(dependencies)
    return graph


def find_layer_dependencies(graph: dict[str, list[str]]) -> dict[tuple[str, str], list[tuple[str, str]]]:
    dependencies = defaultdict(list)
    for source, targets in graph.items():
        source_layer = layer_for(source)
        for target in targets:
            target_layer = layer_for(target)
            if source_layer is None or target_layer is None or source_layer == target_layer:
                continue
            dependencies[(source_layer, target_layer)].append((source, target))
    return {edge: sorted(files) for edge, files in sorted(dependencies.items())}


def find_layer_violations(graph: dict[str, list[str]]) -> list[tuple[str, str, list[tuple[str, str]]]]:
    violations = []
    for (source_layer, target_layer), files in find_layer_dependencies(graph).items():
        if source_layer == "App":
            continue
        if target_layer not in ALLOWED_DEPENDENCIES.get(source_layer, {}):
            violations.append((source_layer, target_layer, files))
    return violations


def find_api_include_violations(repo_root: Path | str, graph: dict[str, list[str]]) -> list[tuple[str, int, str, str]]:
    repo_root = Path(repo_root).resolve()
    source_files = set(graph)
    violations = []
    for source in sorted(source_files):
        if not source.startswith("Engine/EngineAPI/") or Path(source).suffix.lower() not in {".h", ".hpp"}:
            continue
        contents = (repo_root / source).read_text(encoding="utf-8", errors="replace")
        for line_number, line in enumerate(contents.splitlines(), 1):
            match = INCLUDE_PATTERN.match(line)
            if match is None:
                continue
            delimiter, include = match.groups()
            if delimiter != '"':
                continue
            resolved = resolve_include(source, include, source_files)
            if resolved is None:
                include_path = Path(include.replace("\\", "/"))
                if include_path.parent == Path(".") and include_path.name.endswith(".generated.h"):
                    continue
                violations.append((source, line_number, include, "unresolved project include"))
                continue
            if resolved.startswith("Engine/EngineAPI/") or resolved in PUBLIC_API_HEADERS:
                continue
            violations.append((source, line_number, include, resolved))
    return violations


def find_imgui_violations(repo_root: Path | str) -> list[tuple[str, int]]:
    repo_root = Path(repo_root).resolve()
    violations = []
    for root in IMGUI_CHECKED_ROOTS:
        for source in discover_sources(repo_root, root):
            if source.startswith(IMGUI_ALLOWED_ROOTS):
                continue
            contents = (repo_root / source).read_text(encoding="utf-8", errors="replace")
            for match in IMGUI_INCLUDE_PATTERN.finditer(contents):
                violations.append((source, contents.count("\n", 0, match.end()) + 1))
    return violations


def editor_layer_for(source: str) -> str | None:
    parts = Path(source).parts
    return parts[1] if len(parts) > 2 and parts[0] == EDITOR_ROOT.as_posix() else None


def find_editor_layer_violations(repo_root: Path | str) -> list[tuple[str, int, str, str]]:
    repo_root = Path(repo_root).resolve()
    known_files = set(discover_sources(repo_root, EDITOR_ROOT))
    violations = []
    for source in sorted(known_files):
        layer = editor_layer_for(source)
        contents = (repo_root / source).read_text(encoding="utf-8", errors="replace")
        for match in INCLUDE_PATTERN.finditer(contents):
            for base in (Path(source).parent, *EDITOR_INCLUDE_DIRS):
                target = Path(os.path.normpath(base / match.group(2))).as_posix()
                if target in known_files:
                    target_layer = editor_layer_for(target)
                    if target_layer != layer and target_layer not in EDITOR_ALLOWED_DEPENDENCIES.get(layer, set()):
                        violations.append((source, contents.count("\n", 0, match.end()) + 1, layer, target_layer))
                    break
    return violations


def find_test_engine_violations(repo_root: Path | str) -> list[tuple[str, int]]:
    repo_root = Path(repo_root).resolve()
    violations = []

    def check(source: str, pattern: re.Pattern[str]) -> None:
        contents = (repo_root / source).read_text(encoding="utf-8", errors="replace")
        for match in pattern.finditer(contents):
            violations.append((source, contents.count("\n", 0, match.end()) + 1))

    for root in IMGUI_CHECKED_ROOTS:
        if f"{root}/" == TEST_ENGINE_ALLOWED_ROOT:
            continue
        for source in discover_sources(repo_root, root):
            check(source, TEST_ENGINE_INCLUDE_PATTERN)
        for path in sorted((repo_root / root).rglob("*")):
            source = path.relative_to(repo_root).as_posix()
            if source in TEST_ENGINE_BUILD_FILES:
                continue
            if path.name == "CMakeLists.txt":
                check(source, TEST_ENGINE_CMAKE_PATTERN)
            elif path.suffix == ".vcxproj":
                check(source, TEST_ENGINE_MSBUILD_PATTERN)
    return violations


def print_graph(graph: dict[str, list[str]]) -> None:
    dependencies = find_layer_dependencies(graph)
    print("Engine layer dependencies (including each current include edge):")
    for (source_layer, target_layer), files in dependencies.items():
        reason = (
            "Application glue is the top layer and may use every engine layer."
            if source_layer == "App"
            else ALLOWED_DEPENDENCIES.get(source_layer, {}).get(target_layer, "UNREVIEWED dependency")
        )
        print(f"{source_layer} -> {target_layer}: {reason}")
        for source, target in files:
            print(f"  {source} -> {target}")
    if not dependencies:
        print("  (no cross-layer includes)")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Check engine layer dependencies and the public include set for EngineAPI headers."
    )
    parser.add_argument("repo_root", nargs="?", type=Path, default=Path.cwd())
    parser.add_argument("--graph", action="store_true", help="print the current layer dependency graph")
    arguments = parser.parse_args(argv)

    repo_root = arguments.repo_root.resolve()
    graph = build_graph(repo_root)
    layer_dependencies = find_layer_dependencies(graph)
    layer_violations = find_layer_violations(graph)
    api_violations = find_api_include_violations(repo_root, graph)
    imgui_violations = find_imgui_violations(repo_root)
    test_engine_violations = find_test_engine_violations(repo_root)
    editor_violations = find_editor_layer_violations(repo_root)

    if arguments.graph:
        print_graph(graph)
    for source_layer, target_layer, files in layer_violations:
        for source, target in files:
            print(f"{source}: unreviewed layer dependency {source_layer} -> {target_layer} via {target}")
    for source, line, include, resolved in api_violations:
        print(f'{source}:{line}: game API include "{include}" resolves to {resolved}, outside the public set')
    for source, line in imgui_violations:
        print(f"{source}:{line}: Dear ImGui may only be included in {', '.join(IMGUI_ALLOWED_ROOTS)}")
    for source, line in test_engine_violations:
        print(f"{source}:{line}: Dear ImGui Test Engine (EditorUITest) may only be used in {TEST_ENGINE_ALLOWED_ROOT}")
    for source, line, source_layer, target_layer in editor_violations:
        print(f"{source}:{line}: the editor's {source_layer} layer may not use its {target_layer} layer")

    print(
        f"{len(graph)} engine files, {len(layer_dependencies)} cross-layer dependencies, "
        f"{len(layer_violations)} unreviewed dependency edge(s), {len(api_violations)} game API include violation(s), "
        f"{len(imgui_violations)} ImGui include violation(s), {len(test_engine_violations)} Test Engine violation(s), "
        f"{len(editor_violations)} editor layer violation(s)"
    )
    violations = (layer_violations, api_violations, imgui_violations, test_engine_violations, editor_violations)
    return 1 if any(violations) else 0


if __name__ == "__main__":
    sys.exit(main())