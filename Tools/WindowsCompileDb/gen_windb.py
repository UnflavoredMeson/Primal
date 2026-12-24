#!/usr/bin/env python3
# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
"""Generate clang-cl compile databases from the checked-in MSBuild projects."""

from __future__ import annotations

import json
import os
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path


MSBUILD_NS = {"m": "http://schemas.microsoft.com/developer/msbuild/2003"}
PROJECTS = {
    "Engine": Path("Engine/Engine.vcxproj"),
    "EngineTest": Path("EngineTest/EngineTest.vcxproj"),
    "EditorUI": Path("Editor/UI/EditorUI.vcxproj"),
    "EditorCore": Path("Editor/EditorCore.vcxproj"),
    "PrimalEditor": Path("Editor/PrimalEditor.vcxproj"),
    "ContentTools": Path("ContentTools/ContentTools.vcxproj"),
    "ContentToolsGeometry": Path("ContentTools/ContentToolsGeometry.vcxproj"),
    "PrimalImport": Path("PrimalImport/PrimalImport.vcxproj"),
    "UnitTests": Path("UnitTests/UnitTests.vcxproj"),
}
HEADER_ROOTS = ("Engine", "ShaderCompiler", "EngineTest", "ContentTools", "PrimalImport")
HEADER_EXCLUDE_PATTERN = re.compile(r"ThirdParty/|MikkTSpace/|IncludeWindowCpp\.h$")
TEST_NAMES = ("ENTITY_COMPONENTS", "WINDOW", "RENDERER")
CLANG_CL_FLAGS = [
    "clang-cl",
    "--target=x86_64-pc-windows-msvc",
    "/std:c++23preview",
    "/W4",
    "-Wno-unknown-pragmas",
    "-Wno-microsoft-include",
    "-Wno-c++11-narrowing",
]


class GenerationError(Exception):
    """Raised when a project cannot be represented faithfully."""


def local_name(tag: str) -> str:
    return tag.rsplit("}", 1)[-1]


def condition_matches(condition: str | None, configuration: str, platform: str) -> bool:
    if not condition:
        return True
    expected = f"'$(Configuration)|$(Platform)'=='{configuration}|{platform}'"
    normalized = re.sub(r"\s+", "", condition).lower()
    return normalized == re.sub(r"\s+", "", expected).lower()


def split_msbuild_list(value: str | None) -> list[str]:
    if not value:
        return []
    return [entry.strip() for entry in value.split(";") if entry.strip() and "%(" not in entry]


def expand_properties(value: str, properties: dict[str, str]) -> str:
    unresolved = set()

    def replace(match: re.Match[str]) -> str:
        name = match.group(1)
        if name not in properties:
            unresolved.add(name)
            return match.group(0)
        return properties[name]

    expanded = re.sub(r"\$\(([^)]+)\)", replace, value)
    if unresolved:
        names = ", ".join(sorted(unresolved))
        raise GenerationError(f"Unsupported MSBuild properties in '{value}': {names}")
    return expanded


def normalized_path(value: str, base: Path) -> Path:
    value = value.strip().replace("\\", "/")
    if re.match(r"^[A-Za-z]:/", value):
        raise GenerationError(f"Unmapped Windows-only path: {value}")
    path = Path(value)
    if not path.is_absolute():
        path = base / path
    return Path(os.path.normpath(path))


def resolve_source(repo: Path, project_dir: Path, include: str) -> Path:
    relative = Path(include.replace("\\", "/"))
    if relative.is_absolute():
        candidate = Path(os.path.normpath(relative))
    else:
        candidate = Path(os.path.normpath(project_dir / relative))

    parts = candidate.relative_to(repo).parts
    resolved = repo
    for part in parts:
        if not resolved.is_dir():
            raise GenerationError(f"Source path component is not a directory: {resolved}")
        matches = [entry for entry in resolved.iterdir() if entry.name.casefold() == part.casefold()]
        if len(matches) != 1:
            raise GenerationError(f"Cannot resolve MSBuild source path '{include}' under {repo}")
        resolved = matches[0]
    if not resolved.is_file():
        raise GenerationError(f"MSBuild source does not exist: {resolved}")
    return resolved


def get_configurations(root: ET.Element) -> list[tuple[str, str]]:
    configurations = []
    for item in root.findall("m:ItemGroup[@Label='ProjectConfigurations']/m:ProjectConfiguration", MSBUILD_NS):
        include = item.get("Include", "")
        config = item.findtext("m:Configuration", namespaces=MSBUILD_NS)
        platform = item.findtext("m:Platform", namespaces=MSBUILD_NS)
        if (not config or not platform) and "|" in include:
            config, platform = include.split("|", 1)
        if not config or not platform:
            raise GenerationError(f"Invalid ProjectConfiguration entry: {include!r}")
        configurations.append((config, platform))
    if not configurations:
        raise GenerationError("Project has no ProjectConfigurations")
    return configurations


def project_compile_items(root: ET.Element, configuration: str, platform: str) -> list[ET.Element]:
    items = []
    for item in root.findall(".//m:ClCompile", MSBUILD_NS):
        if not item.get("Include") or Path(item.get("Include", "")).suffix.lower() != ".cpp":
            continue
        if condition_matches(item.get("Condition"), configuration, platform):
            items.append(item)
    return items


def discover_headers(repo: Path | str) -> list[str]:
    repo = Path(repo).resolve()
    headers = []
    for top in HEADER_ROOTS:
        root = repo / top
        if not root.is_dir():
            continue
        for directory, _, filenames in os.walk(root):
            for filename in sorted(filenames):
                if not filename.endswith(".h"):
                    continue
                relative = (Path(directory) / filename).relative_to(repo).as_posix()
                if not HEADER_EXCLUDE_PATTERN.search(relative):
                    headers.append(relative)
    return sorted(headers)


def definition_values(
    root: ET.Element, configuration: str, platform: str
) -> tuple[list[str], list[str], list[str]]:
    definitions: list[str] = []
    includes: list[str] = []
    options: list[str] = []
    for group in root.findall("m:ItemDefinitionGroup", MSBUILD_NS):
        if not condition_matches(group.get("Condition"), configuration, platform):
            continue
        for compile_settings in group.findall("m:ClCompile", MSBUILD_NS):
            for entry in compile_settings.findall("m:PreprocessorDefinitions", MSBUILD_NS):
                if condition_matches(entry.get("Condition"), configuration, platform):
                    definitions.extend(split_msbuild_list(entry.text))
            for entry in compile_settings.findall("m:AdditionalIncludeDirectories", MSBUILD_NS):
                if condition_matches(entry.get("Condition"), configuration, platform):
                    includes.extend(split_msbuild_list(entry.text))
            for entry in compile_settings.findall("m:AdditionalOptions", MSBUILD_NS):
                if condition_matches(entry.get("Condition"), configuration, platform) and entry.text:
                    options.extend(entry.text.split())
    return definitions, includes, options


def shared_target_data(
    project_file: Path, configuration: str, platform: str, repo: Path
) -> tuple[dict[str, str], list[str]]:
    properties: dict[str, str] = {
        "SolutionDir": f"{repo}/",
        "ProjectDir": f"{project_file.parent}/",
        "MSBuildProjectDirectory": str(project_file.parent),
        "Platform": platform,
        "PlatformTarget": platform,
        "Configuration": configuration,
    }
    includes: list[str] = []

    def collect_properties(groups: list[ET.Element], base: Path) -> None:
        for group in groups:
            if not condition_matches(group.get("Condition"), configuration, platform):
                continue
            for prop in group:
                name = local_name(prop.tag)
                if not prop.text:
                    continue
                try:
                    expanded = expand_properties(prop.text.strip(), properties)
                except GenerationError:
                    continue
                if name.endswith("Dir"):
                    expanded = str(normalized_path(expanded, base)) + "/"
                properties[name] = expanded

    collect_properties(project_file_root(project_file).findall("m:PropertyGroup", MSBUILD_NS), repo)
    for import_node in project_file_root(project_file).findall("m:Import", MSBUILD_NS):
        raw_import = import_node.get("Project", "")
        if "$(VCTargetsPath)" in raw_import or "$(UserRootDir)" in raw_import:
            continue
        import_value = expand_properties(raw_import, properties)
        target_path = normalized_path(import_value, project_file.parent)
        if not target_path.is_file():
            continue

        target_root = ET.parse(target_path).getroot()
        properties["MSBuildThisFileDirectory"] = f"{target_path.parent}/"
        collect_properties(target_root.findall("m:PropertyGroup", MSBUILD_NS), target_path.parent)

        for group in target_root.findall("m:ItemDefinitionGroup", MSBUILD_NS):
            if not condition_matches(group.get("Condition"), configuration, platform):
                continue
            for compile_settings in group.findall("m:ClCompile", MSBUILD_NS):
                for entry in compile_settings.findall("m:AdditionalIncludeDirectories", MSBUILD_NS):
                    if condition_matches(entry.get("Condition"), configuration, platform):
                        includes.extend(split_msbuild_list(entry.text))
    return properties, includes


def project_file_root(project_file: Path) -> ET.Element:
    return ET.parse(project_file).getroot()


def package_directories(repo: Path, xwin: Path) -> dict[str, Path]:
    packages = {}
    for project_path in PROJECTS.values():
        root = project_file_root(repo / project_path)
        for import_node in root.findall("m:Import", MSBUILD_NS):
            match = re.search(r"packages[\\/](Microsoft\.Direct3D\.[^\\/]+)[\\/]build[\\/]native", import_node.get("Project", ""), re.I)
            if match:
                package = match.group(1)
                packages[package.split(".")[2]] = xwin / "packages" / package / "build" / "native" / "include"
    return packages


def project_extra_includes(
    project_name: str, repo: Path, xwin: Path, packages: dict[str, Path]
) -> list[Path]:
    extras: list[Path] = []
    if project_name in {"Engine", "EditorUI", "EditorCore", "PrimalEditor", "EngineTest", "PrimalImport", "UnitTests"}:
        extras.append(repo / "build" / "linux-debug" / "Engine" / "reflection" / "Engine")
    if project_name in {"Engine", "EngineTest"}:
        for package in ("D3D12", "DXC"):
            if package in packages:
                extras.append(packages[package])
        extras.extend([xwin / "vk-include", repo / "build" / "_deps" / "msbuild" / "VulkanMemoryAllocator-3.5.0" / "include"])
    if project_name == "EngineTest":
        extras.extend([repo / "ShaderCompiler", repo / "ContentTools"])
    if project_name in {"EditorUI", "EditorCore", "PrimalEditor", "UnitTests"}:
        dependencies = repo / "build" / "linux-debug" / "_deps"
        extras.extend([dependencies / "imgui-src", dependencies / "icons_lucide-src", dependencies / "stb_image-src"])
        if project_name == "EditorUI":
            extras.append(dependencies / "imguizmo-src" / "src")
        if project_name in {"EditorCore", "UnitTests"}:
            extras.append(dependencies / "nlohmann_json-src")
        if project_name == "UnitTests":
            extras.append(dependencies / "imgui_test_engine-src" / "imgui_test_engine")
    if project_name == "ContentTools":
        extras.extend([xwin / "directxtex", xwin / "contenttools-inc", xwin / "vk-include"])
    if project_name == "PrimalImport":
        extras.append(xwin / "vk-include")
    if project_name == "UnitTests":
        extras.append(xwin / "vk-include")
    if project_name == "UnitTests":
        extras.append(repo / "build" / "linux-debug" / "_deps" / "doctest-src")
    return extras


def uses_vulkan_props(root: ET.Element) -> bool:
    return any(
        "Vulkan.props" in import_node.get("Project", "")
        for import_node in root.findall("m:Import", MSBUILD_NS)
    )


def expand_include(
    include: str, properties: dict[str, str], project_dir: Path, xwin: Path
) -> Path:
    if re.fullmatch(r"\$\(FBXSDKDir\)[\\/]include", include, re.I):
        return xwin / "contenttools-inc"
    if re.fullmatch(r"\$\(PrimalDirectXTexDir\)", include, re.I):
        return xwin / "directxtex"
    if re.fullmatch(r"\$\(VULKAN_SDK\)[\\/]Include", include, re.I):
        return xwin / "vk-include"
    expanded = expand_properties(include, properties).strip().replace("\\", "/")
    if re.match(r"^[A-Za-z]:/", expanded):
        if "autodesk/fbx" in expanded.casefold():
            return xwin / "contenttools-inc"
        raise GenerationError(f"Cannot map Windows include path into xwin: {expanded}")
    return normalized_path(expanded, project_dir)


def expand_definition(definition: str, properties: dict[str, str]) -> str:
    project_dir_expression = r"$(ProjectDir.Replace('\','/'))"
    project_dir = properties["ProjectDir"].replace("\\", "/")
    solution_dir_expression = r"$(SolutionDir.Replace('\','/'))"
    solution_dir = properties["SolutionDir"].replace("\\", "/")
    expanded = definition.replace(project_dir_expression, project_dir).replace(solution_dir_expression, solution_dir)
    return (
        expanded.replace("$(SolutionDir)", solution_dir)
        .replace("$(ProjectDir)", project_dir)
        .replace("$(Configuration)", properties["Configuration"])
        .replace("$(Platform)", properties["Platform"])
    )


def per_file_values(
    item: ET.Element, configuration: str, platform: str
) -> tuple[list[str], list[str], list[str]]:
    definitions: list[str] = []
    includes: list[str] = []
    options: list[str] = []
    for entry in item:
        if not condition_matches(entry.get("Condition"), configuration, platform):
            continue
        name = local_name(entry.tag)
        if name == "PreprocessorDefinitions":
            definitions.extend(split_msbuild_list(entry.text))
        elif name == "AdditionalIncludeDirectories":
            includes.extend(split_msbuild_list(entry.text))
        elif name == "AdditionalOptions" and entry.text:
            options.extend(entry.text.split())
    return definitions, includes, options


def project_flags(root: ET.Element, configuration: str, platform: str) -> list[str]:
    flags = ["/EHsc"]
    for group in root.findall("m:PropertyGroup", MSBUILD_NS):
        if not condition_matches(group.get("Condition"), configuration, platform):
            continue
        character_set = group.findtext("m:CharacterSet", namespaces=MSBUILD_NS)
        if character_set == "Unicode":
            flags.extend(["/DUNICODE", "/D_UNICODE"])

    for group in root.findall("m:ItemDefinitionGroup", MSBUILD_NS):
        if not condition_matches(group.get("Condition"), configuration, platform):
            continue
        settings = group.find("m:ClCompile", MSBUILD_NS)
        if settings is None:
            continue
        for node in settings:
            if not condition_matches(node.get("Condition"), configuration, platform):
                continue
            name = local_name(node.tag)
            value = (node.text or "").strip()
            if name == "ExceptionHandling" and value.lower() == "false":
                flags.remove("/EHsc")
                flags.append("-fno-exceptions")
            elif name == "ExceptionHandling" and value.lower() != "false":
                flags[:] = [flag for flag in flags if flag != "-fno-exceptions"]
                if "/EHsc" not in flags:
                    flags.append("/EHsc")
            elif name == "RuntimeTypeInfo" and value.lower() == "false":
                flags.append("/GR-")
            elif name == "FloatingPointModel" and value.lower() == "fast":
                flags.append("/fp:fast")
            elif name == "EnableEnhancedInstructionSet" and value == "AdvancedVectorExtensions2":
                flags.append("/arch:AVX2")
            elif name == "ConformanceMode" and value.lower() == "true":
                flags.append("/permissive-")
    return flags


def build_database(
    project_name: str,
    project_file: Path,
    repo: Path,
    xwin: Path,
    packages: dict[str, Path],
    configuration: str,
    platform: str,
) -> list[dict[str, object]]:
    root = project_file_root(project_file)
    project_dir = project_file.parent
    properties, shared_includes = shared_target_data(project_file, configuration, platform, repo)
    definitions, project_includes, project_options = definition_values(root, configuration, platform)
    definitions = [expand_definition(value, properties) for value in definitions if not value.startswith("%(")]
    if uses_vulkan_props(root) and "VK_NO_PROTOTYPES" not in definitions:
        definitions.append("VK_NO_PROTOTYPES")
    includes = []
    for item in [*shared_includes, *project_includes]:
        if item.strip() in {"$(PrimalReflectDir)", "$(PrimalEngineReflectDir)"}:
            continue
        includes.append(expand_include(item, properties, project_dir, xwin))
    includes.extend(project_extra_includes(project_name, repo, xwin, packages))
    includes = list(dict.fromkeys(str(path) for path in includes))
    config_flags = project_flags(root, configuration, platform)
    base_args = [*CLANG_CL_FLAGS, "/winsysroot", str(xwin / "sysroot"), *config_flags]
    base_args.extend(f"/D{definition}" for definition in definitions)
    base_args.extend(f"-I{include}" for include in includes)
    base_args.extend(project_options)

    entries = []
    for item in project_compile_items(root, configuration, platform):
        source = resolve_source(repo, project_dir, item.get("Include", ""))
        file_definitions, file_includes, file_options = per_file_values(item, configuration, platform)
        args = list(base_args)
        args.extend(f"/D{definition}" for definition in file_definitions if not definition.startswith("%("))
        args.extend(f"-I{expand_include(include, properties, project_dir, xwin)}" for include in file_includes)
        args.extend(file_options)
        args.extend(["/c", str(source)])
        entries.append(
            {
                "directory": str(project_dir),
                "file": str(source),
                "arguments": args,
            }
        )
    if not entries:
        raise GenerationError(f"No C++ sources found in {project_file} for {configuration}|{platform}")
    return entries


def build_header_database(repo: Path, xwin: Path, packages: dict[str, Path], out: Path) -> list[dict[str, object]]:
    project_file = repo / PROJECTS["EngineTest"]
    root = project_file_root(project_file)
    configuration, platform = "Debug", "x64"
    if (configuration, platform) not in get_configurations(root):
        raise GenerationError(f"EngineTest has no {configuration}|{platform} configuration for header checks")

    project_dir = project_file.parent
    properties, shared_includes = shared_target_data(project_file, configuration, platform, repo)
    _, project_includes, project_options = definition_values(root, configuration, platform)
    includes = []
    for item in [*shared_includes, *project_includes]:
        if item.strip() in {"$(PrimalReflectDir)", "$(PrimalEngineReflectDir)"}:
            continue
        includes.append(expand_include(item, properties, project_dir, xwin))
    includes.extend(project_extra_includes("EngineTest", repo, xwin, packages))
    includes.extend(
        [
            repo / "ContentTools",
            repo / "PrimalImport",
            xwin / "directxtex",
            xwin / "contenttools-inc",
            xwin / "vk-include",
        ]
    )
    includes = list(dict.fromkeys(str(path) for path in includes))

    header_defines = ["_DEBUG", "_LIB", "USE_WITH_EDITOR", "VK_NO_PROTOTYPES", *(f"TEST_{name}=0" for name in TEST_NAMES)]
    base_arguments = [
        *CLANG_CL_FLAGS,
        "/winsysroot",
        str(xwin / "sysroot"),
        *project_flags(root, configuration, platform),
        *(f"/D{definition}" for definition in header_defines),
        *(f"-I{include}" for include in includes),
        *project_options,
    ]

    translation_unit_dir = out / "headers" / "tu"
    translation_unit_dir.mkdir(parents=True, exist_ok=True)
    entries = []
    for relative in discover_headers(repo):
        translation_unit = translation_unit_dir / (re.sub(r"[/.]", "_", relative) + ".cpp")
        translation_unit.write_text(f'#include "{repo / relative}"\n', encoding="utf-8")
        source_root = relative.split("/", 1)[0]
        entries.append(
            {
                "directory": str(repo / source_root),
                "file": str(translation_unit),
                "arguments": [*base_arguments, "/c", str(translation_unit)],
            }
        )
    return entries


def main(argv: list[str]) -> int:
    if len(argv) != 4:
        print(f"Usage: {Path(argv[0]).name} <repo> <xwin dir> <out dir>", file=sys.stderr)
        return 2

    repo, xwin, out = (Path(arg).resolve() for arg in argv[1:])
    if not repo.is_dir():
        raise GenerationError(f"Repository directory does not exist: {repo}")
    if not xwin.is_dir() or not (xwin / "sysroot").is_dir():
        raise GenerationError(f"xwin directory must contain a sysroot directory: {xwin}")

    packages = package_directories(repo, xwin)
    generated = 0
    database_names = []
    out.mkdir(parents=True, exist_ok=True)
    for project_name, relative_project in PROJECTS.items():
        project_file = repo / relative_project
        if not project_file.is_file():
            continue
        root = project_file_root(project_file)
        for configuration, platform in get_configurations(root):
            entries = build_database(
                project_name,
                project_file,
                repo,
                xwin,
                packages,
                configuration,
                platform,
            )
            database_name = f"{project_name.lower()}-{configuration.lower()}"
            database_dir = out / database_name
            database_dir.mkdir(parents=True, exist_ok=True)
            database_file = database_dir / "compile_commands.json"
            database_file.write_text(json.dumps(entries, indent=2) + "\n", encoding="utf-8")
            database_names.append(database_name)
            generated += len(entries)
            print(f"{database_name}: {len(entries)} source files -> {database_file}")

    header_entries = build_header_database(repo, xwin, packages, out)
    header_database_name = "headers"
    header_database_dir = out / header_database_name
    header_database_dir.mkdir(parents=True, exist_ok=True)
    header_database_file = header_database_dir / "compile_commands.json"
    header_database_file.write_text(json.dumps(header_entries, indent=2) + "\n", encoding="utf-8")
    database_names.append(header_database_name)
    generated += len(header_entries)
    print(f"{header_database_name}: {len(header_entries)} header files -> {header_database_file}")

    if not generated:
        raise GenerationError("No compile databases were generated")
    (out / "databases.json").write_text(json.dumps(database_names, indent=2) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main(sys.argv))
    except (GenerationError, ET.ParseError, OSError) as error:
        print(f"gen_windb.py: error: {error}", file=sys.stderr)
        raise SystemExit(1) from error