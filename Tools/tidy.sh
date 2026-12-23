#!/usr/bin/env bash
set -euo pipefail

repo_root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"

if [[ $# -gt 1 ]]; then
    printf 'Usage: %s [xwin-directory]\n' "$0" >&2
    exit 2
fi

xwin_dir="${1:-${XWIN_DIR:-}}"
if [[ -z "$xwin_dir" ]]; then
    printf 'Provide the xwin directory as an argument or set XWIN_DIR.\n' >&2
    exit 2
fi
if [[ ! -d "$xwin_dir/sysroot" ]]; then
    printf 'The xwin directory must contain a sysroot: %s\n' "$xwin_dir" >&2
    exit 2
fi
xwin_dir="$(cd -- "$xwin_dir" && pwd)"

for command_name in python3 cmake clang-tidy run-clang-tidy clang-cl; do
    if ! command -v "$command_name" >/dev/null 2>&1; then
        printf 'Required command not found on PATH: %s\n' "$command_name" >&2
        exit 127
    fi
done

linux_database="$repo_root/build/linux-debug"
if [[ ! -f "$linux_database/compile_commands.json" ]]; then
    printf 'Linux compile database not found: %s\n' "$linux_database/compile_commands.json" >&2
    exit 2
fi

cd "$repo_root"
printf 'Building engine reflection outputs...\n'
cmake --build --preset linux-debug --target Engine
printf 'Checking standalone headers...\n'
cmake --build --preset linux-debug --target header_check
printf 'Checking include cycles...\n'
python3 "$repo_root/Tools/check_include_cycles.py" "$repo_root"
printf 'Checking logging usage...\n'
python3 "$repo_root/Tools/check_log_usage.py" "$repo_root"

printf 'Linting Linux compile database...\n'
# Exclude CMake's generated std.compat module entry; clang-tidy cannot consume its missing BMI.
run-clang-tidy -p "$linux_database" \
    'Engine/(?!CMakeFiles/)|/Editor/(App|Model|Panels|UI)/|Engine/Graphics/Vulkan/|EngineTest/|GraphicsTests/|ReflectionTool/|PrimalImport/|ContentTools/(?!ThirdParty/)|UnitTests/(Ibl|TextureImport|FbxImport|PrimitiveMesh|Platform|VulkanLoader|VulkanDevice|VulkanResource|VulkanContent|EnginePacking|PrimalImport|Camera|LightSet|Scene|EditorModel|EditorPanel|EditorTheme|EditorUi|EditorWidget|PlatformTrash|Process|Dialog)Tests\.cpp$|UnitTests/UiTestEngine\.cpp$'

windows_database="$repo_root/build/windows-db"
printf 'Generating Windows compile databases...\n'
python3 "$repo_root/Tools/WindowsCompileDb/gen_windb.py" "$repo_root" "$xwin_dir" "$windows_database"

database_index="$windows_database/databases.json"
database_names="$(python3 -c 'import json,sys; from pathlib import Path; print("\n".join(json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))))' "$database_index")"
if [[ -z "$database_names" ]]; then
    printf 'No Windows compile databases listed in %s\n' "$database_index" >&2
    exit 1
fi
mapfile -t database_name_array <<< "$database_names"

for database_name in "${database_name_array[@]}"; do
    [[ -n "$database_name" ]] || continue
    printf 'Linting Windows database %s...\n' "$database_name"
    run-clang-tidy -p "$windows_database/$database_name" -checks=-readability-duplicate-include
done