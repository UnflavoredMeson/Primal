# Windows clang-tidy compile databases

`gen_windb.py` reads the checked-in `.vcxproj` files and emits separate clang-cl compilation databases for each project configuration, plus a database that compiles eligible headers as standalone translation units. Missing or stale project source paths are treated as errors.

## Prerequisites

- Python 3.10 or later.
- Clang/clang-tidy 23, including `clang-cl`, `clang-tidy`, and `run-clang-tidy` on `PATH`.
- An xwin sysroot at `<xwin dir>/sysroot`.
- The Windows-targeted third-party headers used by this checkout under the supplied xwin directory:
  - `packages/Microsoft.Direct3D.D3D12.<version>/build/native/include`
  - `packages/Microsoft.Direct3D.DXC.<version>/build/native/include`
  - `vk-include`, `directxtex`, and `contenttools-inc`
- `contenttools-inc` must include the FBX SDK headers used by `ContentTools/FbxImporter.cpp`. The Windows-only FBX SDK include path in the project file is mapped to this supplied directory; no machine-specific absolute path is committed.
- The DirectXMath include path from `msbuild/PrimalDependencies.targets` (normally populated by the MSBuild dependency setup).
- Configure the Linux CMake build so doctest is downloaded to `build/linux-debug/_deps/doctest-src` for the `UnitTests` databases.

The D3D12 and DXC package identifiers are read from the project imports. The generator expands project/configuration include directories, preprocessor definitions, and the shared MSBuild dependency target, then adds the relevant xwin-provided headers. `Engine` gets Debug, DebugEditor, Release, and ReleaseEditor databases; the other projects get only configurations present in their project files. Each configuration remains separate because its definitions and compile options can differ. `UnitTests` uses the doctest headers from the Linux CMake download. The `headers` database compiles `.h` files under `Engine`, `ShaderCompiler`, `EngineTest`, and `ContentTools` with editor definitions and all tests disabled; third-party headers, `MikkTSpace`, `FbxImporter.h`, and `IncludeWindowCpp.h` are excluded.

## Generate

```sh
python3 Tools/WindowsCompileDb/gen_windb.py "$PWD" /path/to/xwin build/windows-db
```

The command writes `compile_commands.json` under directories such as `build/windows-db/engine-debug/`, `build/windows-db/enginetest-release/`, and `build/windows-db/headers/`. Generated header translation units are stored under `build/windows-db/headers/tu/`; `databases.json` indexes all databases for the runner. The output directory is generated state and should not be committed.

For a single database, run clang-tidy from that database directory (the repository's `Tools/tidy.sh` coordinates all Linux and Windows databases):

```sh
run-clang-tidy -p build/windows-db/engine-debug -checks=-readability-duplicate-include
```

The Windows command-line check override avoids duplicate-include findings that are specific to clang-cl's Windows headers. The generator intentionally uses `/std:c++23preview`, matching the required clang-cl 23 mode rather than MSBuild's `stdcpp23` spelling.

## Run the full local lint workflow

Use the repository pre-push entry point with the xwin directory:

```sh
Tools/tidy.sh /path/to/xwin
# or set XWIN_DIR=/path/to/xwin and run Tools/tidy.sh
```

The script runs the Linux database first, generates the Windows databases, then lints each indexed database with the duplicate-include override. It excludes only CMake's generated `std.compat.cc` module entry from the Linux run because its BMI is unavailable to clang-tidy; all repository translation units remain included.

## Test the generator

The unit test creates a temporary sysroot-shaped fixture under `build/` and verifies all project/configuration databases, source paths, and required flags without needing a Windows SDK:

```sh
python3 -m unittest discover -s Tools/WindowsCompileDb -p 'test_*.py'
```