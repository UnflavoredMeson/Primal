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
#   Tools/CI/ci.sh coverage
#   Tools/CI/ci.sh graphics [Debug|Release]
set -euo pipefail

cd "$(dirname "$0")/../.."

readonly jobs=${PRIMAL_CI_JOBS:-$(nproc)}

usage() {
    printf 'Usage: %s {checks|build <preset>|tidy|sanitizers|tsan|coverage|graphics [Debug|Release]}\n' "$0" >&2
    printf 'Build presets: linux-debug, linux-release, linux-gcc-debug, linux-gcc-release\n' >&2
}

# Runs a command with a display: xvfb-run when it is installed, the session's display otherwise. Returns 2 when
# there is neither, so the caller can skip the program.
run_with_display() {
    local -a runner=()
    if command -v xvfb-run > /dev/null 2>&1; then
        runner=(xvfb-run -a)
    elif [[ -z ${DISPLAY:-}${WAYLAND_DISPLAY:-} ]]; then
        return 2
    fi
    "${runner[@]}" "$@"
}

# The graphics tests (GraphicsTests/, doctest) open windows and render. With xvfb-run installed they run on a virtual
# X display; a machine with neither xvfb-run nor a display cannot run them (not a broken renderer).
# Returns 2 when it cannot run (no display), 1 when the tests failed.
run_graphics_tests() {
    local config=$1
    printf 'Running the graphics tests (%s)\n' "$config"
    local status=0
    run_with_display env PRIMAL_TEST_REQUIRE_VALIDATION=1 PRIMAL_REQUIRE_GPU=1 "x64/${config}/GraphicsTests" || status=$?
    if ((status == 2)); then
        printf 'The graphics tests need a display: install xvfb-run (xorg-server-xvfb) or run in a desktop session.\n' >&2
    fi
    return "$status"
}

# The graphics tests need a display: a machine without one skips them.
run_graphics_tests_or_skip() {
    local status=0
    run_graphics_tests "$1" || status=$?
    if ((status == 2)); then
        printf 'Skipping the graphics tests: no display.\n'
        return 0
    fi
    return "$status"
}

# The renderer test (EngineTest) opens windows too, so it needs a display like the graphics tests. Returns 2 when it
# cannot run (no display), 1 when the test failed.
run_renderer_test() {
    local config=$1
    printf 'Running the renderer test (%s)\n' "$config"
    local status=0
    run_with_display "x64/${config}/EngineTest" || status=$?
    if ((status == 2)); then
        printf 'The renderer test needs a display: install xvfb-run (xorg-server-xvfb) or run in a desktop session.\n' >&2
    fi
    return "$status"
}

# The renderer test needs a display: a machine without one skips it.
run_renderer_test_or_skip() {
    local status=0
    run_renderer_test "$1" || status=$?
    if ((status == 2)); then
        printf 'Skipping the renderer test: no display.\n'
        return 0
    fi
    return "$status"
}

run_tests() {
    local preset=$1
    local configuration=$2

    PRIMAL_REQUIRE_GPU=1 ctest --test-dir "build/${preset}" --output-on-failure -LE graphics
    printf 'q\n' | "x64/${configuration}/EngineTest"
    run_graphics_tests_or_skip "${configuration}"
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
    cmake --build --preset linux-debug --target Engine EngineMain EditorUI PrimalEditor EngineTest ShaderCompilerTool UnitTests GraphicsTests --parallel "$jobs"
    run-clang-tidy -p build/linux-debug -j "$jobs" '-warnings-as-errors=*' \
        'Engine/(?!CMakeFiles/)|/Editor/(App|Model|Panels|UI)/|Engine/Graphics/Vulkan/|ContentTools/(?!ThirdParty/)|PrimalImport/|EngineTest/|GraphicsTests/|ReflectionTool/|ShaderCompilerTool/|ShaderCompiler/|UnitTests/(ShaderCompiler|ShaderLayout|ShaderSharedTypes|ShaderManifest|ShaderPack|ShaderHotReload|Ibl|TextureImport|FbxImport|PrimitiveMesh|Platform|VulkanLoader|VulkanDevice|VulkanResource|VulkanContent|EnginePacking|PrimalImport|Camera|LightSet|Scene|AssetImport|EditorImport|EditorModel|EditorPanel|EditorTheme|EditorUi|EditorWidget|PlatformTrash|Process|Dialog)Tests\.cpp$|UnitTests/UiTestEngine\.cpp$'
}

sanitizers() {
    local build_dir=build/ci-sanitizers
    local lsan_options="${LSAN_OPTIONS:+${LSAN_OPTIONS}:}suppressions=$PWD/Tools/CI/lsan.supp"
    local asan_options="${ASAN_OPTIONS:+${ASAN_OPTIONS}:}suppressions=$PWD/Tools/CI/asan.supp"

    cmake -S . -B "$build_dir" -G Ninja \
        -DCMAKE_BUILD_TYPE=Debug \
        -DCMAKE_CXX_COMPILER=clang++ \
        -DPRIMAL_ENABLE_SANITIZERS=ON
    cmake --build "$build_dir" --parallel "$jobs"
    PRIMAL_REQUIRE_GPU=1 LSAN_OPTIONS="$lsan_options" ASAN_OPTIONS="$asan_options" ctest --test-dir "$build_dir" --output-on-failure -LE graphics
    printf 'q\n' | PRIMAL_REQUIRE_GPU=1 LSAN_OPTIONS="$lsan_options" ASAN_OPTIONS="$asan_options" x64/Debug/EngineTest
}

tsan() {
    # Third-party threads (lavapipe, LLVM, the Vulkan validation layer) are not built with TSan, so their races and
    # lock orders are suppressed (Tools/CI/tsan.supp).
    local tsan_options="${TSAN_OPTIONS:+${TSAN_OPTIONS}:}halt_on_error=1:suppressions=${PWD}/Tools/CI/tsan.supp"

    cmake --preset linux-tsan
    cmake --build --preset linux-tsan --parallel "$jobs"
    PRIMAL_REQUIRE_GPU=1 TSAN_OPTIONS="$tsan_options" ctest --test-dir build/linux-tsan --output-on-failure -LE graphics
    printf 'q\n' | TSAN_OPTIONS="$tsan_options" x64/Debug/EngineTest

    # The graphics tests under TSan: the renderer, its jobs and the parallel recording.
    TSAN_OPTIONS="$tsan_options" run_graphics_tests_or_skip Debug

    # The renderer test under TSan: the parallel preparation and the parallel recording. The stress spheres make the
    # scene big enough for the jobs to run. It opens windows, so it needs a display like the graphics tests.
    cmake --preset linux-tsan-renderer
    cmake --build --preset linux-tsan-renderer --parallel "$jobs"
    # The renderer test draws the test models, so it needs the assets: the hash-pinned finished-asset archive (the
    # local source assets are not in the repository).
    cmake --build --preset linux-tsan-renderer --target EngineTestAssets --parallel "$jobs"
    PRIMAL_TEST_EXTRA_SPHERES=6400 PRIMAL_TEST_LIGHTS=64 PRIMAL_TEST_VSYNC=0 PRIMAL_TEST_FRAMES=120 \
        TSAN_OPTIONS="$tsan_options" run_renderer_test_or_skip Debug
}

# Code coverage of the unit and graphics tests (clang's source-based coverage): a summary and an HTML report in
# build/coverage/. Counts the engine, not the tests themselves, third-party code or generated files.
coverage() {
    local build_dir=build/linux-debug-coverage
    local output_dir=build/coverage

    cmake --preset linux-debug -B "$build_dir" -DPRIMAL_ENABLE_COVERAGE=ON
    cmake --build "$build_dir" --target UnitTests GraphicsTests --parallel "$jobs"

    rm -rf "$output_dir"
    mkdir -p "$output_dir/profiles"
    # %p: one file per process; %m: per binary.
    export LLVM_PROFILE_FILE="${PWD}/${output_dir}/profiles/%p-%m.profraw"
    "x64/Debug/UnitTests"
    run_graphics_tests_or_skip Debug
    unset LLVM_PROFILE_FILE

    llvm-profdata merge -sparse "${output_dir}"/profiles/*.profraw -o "${output_dir}/tests.profdata"
    local -a objects=(x64/Debug/libPrimalEngine.so -object x64/Debug/UnitTests -object x64/Debug/GraphicsTests)
    local -a options=(
        -instr-profile="${output_dir}/tests.profdata"
        -ignore-filename-regex='(^|/)(build|_deps|ThirdParty|UnitTests|GraphicsTests)/|^/usr/|\.generated\.h$'
    )
    llvm-cov report "${objects[@]}" "${options[@]}" | tee "${output_dir}/summary.txt"
    llvm-cov show "${objects[@]}" "${options[@]}" -format=html -output-dir="${output_dir}/html" -show-line-counts-or-regions
    printf 'HTML report: %s/html/index.html\n' "$output_dir"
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
    coverage)
        (($# == 1)) || { usage; exit 2; }
        coverage
        ;;
    graphics)
        (($# <= 2)) || { usage; exit 2; }
        run_graphics_tests "${2:-Debug}"
        ;;
    *)
        usage
        exit 2
        ;;
esac