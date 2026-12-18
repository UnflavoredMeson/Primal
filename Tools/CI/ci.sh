#!/usr/bin/env bash
# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
#
# The Linux jobs in .forgejo/workflows/linux.yml. Each job can also be run locally:
#
#   Tools/CI/ci.sh checks
#   Tools/CI/ci.sh build linux-debug
#   Tools/CI/ci.sh tidy
#   Tools/CI/ci.sh sanitizers
#   Tools/CI/ci.sh tsan
set -euo pipefail

cd "$(dirname "$0")/../.."

readonly jobs=${PRIMAL_CI_JOBS:-$(nproc)}

usage() {
    printf 'Usage: %s {checks|build <preset>|tidy|sanitizers|tsan}\n' "$0" >&2
    printf 'Build presets: linux-debug, linux-release, linux-gcc-debug, linux-gcc-release\n' >&2
}

run_tests() {
    local preset=$1
    local configuration=$2

    PRIMAL_REQUIRE_GPU=1 ctest --test-dir "build/${preset}" --output-on-failure
    printf 'q\n' | "x64/${configuration}/EngineTest"
}

checks() {
    local path
    local -a source_files=()
    while IFS= read -r -d '' path; do
        if [[ -f "$path" ]]; then
            source_files+=("$path")
        fi
    done < <(git ls-files -z -- '*.c' '*.cc' '*.cpp' '*.cxx' '*.h' '*.hh' '*.hpp' '*.hxx')
    if ((${#source_files[@]})); then
        printf '%s\0' "${source_files[@]}" | xargs -0 -r clang-format --dry-run --Werror
    fi

    python3 Tools/check_include_cycles.py
    python3 Tools/check_layers.py
    python3 Tools/check_log_usage.py
    python3 Tools/check_math_usage.py
    python3 Tools/test_check_include_cycles.py
    python3 Tools/test_check_layers.py
    python3 Tools/test_check_log_usage.py
    python3 Tools/test_check_math_usage.py
    python3 -I Tools/test_shader_blob.py
    python3 Tools/WindowsCompileDb/test_gen_windb.py
}

build() {
    local preset=$1
    local configuration

    case "$preset" in
        linux-debug|linux-gcc-debug) configuration=Debug ;;
        linux-release|linux-gcc-release) configuration=Release ;;
        *)
            printf 'Unknown build preset: %s\n' "$preset" >&2
            usage
            exit 2
            ;;
    esac

    cmake --preset "$preset"
    cmake --build --preset "$preset" --parallel "$jobs"
    cmake --build --preset "$preset" --target header_check --parallel "$jobs"
    run_tests "$preset" "$configuration"
}

tidy() {
    cmake --preset linux-debug
    cmake --build --preset linux-debug --target Engine EngineTest ShaderCompilerTool UnitTests --parallel "$jobs"
    run-clang-tidy -p build/linux-debug -j "$jobs" '-warnings-as-errors=*' \
        'Engine/(?!CMakeFiles/)|Engine/Graphics/Vulkan/|ContentTools/(?!ThirdParty/)|PrimalImport/|EngineTest/|ReflectionTool/|ShaderCompilerTool/|EngineDLL/Shader(Compilation|Manifest|HotReload)\.cpp$|UnitTests/(ShaderCompiler|ShaderLayout|ShaderSharedTypes|ShaderManifest|ShaderPack|ShaderHotReload|Ibl|TextureImport|FbxImport|PrimitiveMesh|Platform|VulkanLoader|VulkanDevice|VulkanResource|VulkanContent|EnginePacking|PrimalImport|Camera|LightSet|Scene)Tests\.cpp$'
}

sanitizers() {
    local build_dir=build/ci-sanitizers
    local lsan_options="${LSAN_OPTIONS:+${LSAN_OPTIONS}:}suppressions=$PWD/Tools/CI/lsan.supp"

    cmake -S . -B "$build_dir" -G Ninja \
        -DCMAKE_BUILD_TYPE=Debug \
        -DCMAKE_CXX_COMPILER=clang++ \
        -DPRIMAL_ENABLE_SANITIZERS=ON
    cmake --build "$build_dir" --parallel "$jobs"
    PRIMAL_REQUIRE_GPU=1 LSAN_OPTIONS="$lsan_options" ctest --test-dir "$build_dir" --output-on-failure
    printf 'q\n' | PRIMAL_REQUIRE_GPU=1 LSAN_OPTIONS="$lsan_options" x64/Debug/EngineTest
}

tsan() {
    local tsan_options="${TSAN_OPTIONS:+${TSAN_OPTIONS}:}halt_on_error=1"

    cmake --preset linux-tsan
    cmake --build --preset linux-tsan --parallel "$jobs"
    PRIMAL_REQUIRE_GPU=1 TSAN_OPTIONS="$tsan_options" ctest --test-dir build/linux-tsan --output-on-failure
    printf 'q\n' | TSAN_OPTIONS="$tsan_options" x64/Debug/EngineTest

    # The renderer test under TSan: the parallel preparation and the parallel recording. The stress spheres make the
    # scene big enough for the jobs to run.
    cmake --preset linux-tsan-renderer
    cmake --build --preset linux-tsan-renderer --parallel "$jobs"
    PRIMAL_TEST_EXTRA_SPHERES=6400 PRIMAL_TEST_LIGHTS=64 PRIMAL_TEST_VSYNC=0 PRIMAL_TEST_FRAMES=120 \
        TSAN_OPTIONS="$tsan_options" x64/Debug/EngineTest
}

if (($# == 0)); then
    usage
    exit 2
fi

case "$1" in
    checks)
        (($# == 1)) || { usage; exit 2; }
        checks
        ;;
    build)
        (($# == 2)) || { usage; exit 2; }
        build "$2"
        ;;
    tidy)
        (($# == 1)) || { usage; exit 2; }
        tidy
        ;;
    sanitizers)
        (($# == 1)) || { usage; exit 2; }
        sanitizers
        ;;
    tsan)
        (($# == 1)) || { usage; exit 2; }
        tsan
        ;;
    *)
        usage
        exit 2
        ;;
esac