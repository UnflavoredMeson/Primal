# Primal_Plus_Plus

Primal_Plus_Plus is my rebuild of [Arash Khatami's Primal](https://github.com/TheGameEngineers/Primal) game engine. I started from his Windows-only Direct3D 12 engine and redoing it as a  Linux, Vulkan, cross-platform editor and engine. The main reason is to learn each system properly, so the code is built stage by stage with the rules and tests written down as I go.

- **Backlog:** [Forgejo issues](https://forgejo.unflavoredmeson.com/UnflavoredMeson/Primal_Plus_Plus/issues) and the pinned [Roadmap](https://forgejo.unflavoredmeson.com/UnflavoredMeson/Primal_Plus_Plus/issues/75)
- **Wiki:** [project wiki](https://forgejo.unflavoredmeson.com/UnflavoredMeson/Primal_Plus_Plus/wiki) — current state, architecture, systems and history
- **License:** MIT (Arash's original license and copyright headers stay on his files)

## Current state

S0-S5 are done: Linux and Windows builds, one shared engine library, math, ECS/actors groundwork, reflection, build-time shaders, and ContentTools + `PrimalImport` on both OSes. S6 Renderer is next: shared renderer modules, D3D12 refit, Vulkan backend, graphics tests, UI pass and offscreen surfaces.

The old WPF editor is frozen in `PrimalEditor/` as reference and is not part of the normal build. The new editor is C++ on Dear ImGui inside the engine; actor editing, content browser and game code building/run are later stages. The old `EngineDLL` remains only until S6 retires it.

## Repository layout

- `Engine/` — shared engine library (`PrimalEngine`): platform, jobs/frame, ECS, reflection, transforms, components, content, graphics, logging.
- `EngineMain/` — small `main`/`WinMain` wrapper for game executables.
- `EngineTest/` — interactive test program (entity components, window, renderer).
- `UnitTests/` — doctest tests, including GPU IBL tests on Vulkan.
- `ContentTools/` — static asset import/processing libraries: ufbx, MikkTSpace, DirectXTex/stb_image, Vulkan compute IBL, engine packing.
- `PrimalImport/` — command-line importer and batch manifest runner.
- `ShaderCompilerTool/` — `PrimalShaderCompiler`: DXC build of engine shaders and shader packs.
- `ReflectionTool/` — `PrimalReflectGen` marker generator.
- `EngineDLL/` — old WPF editor C API (retiring in S6).
- `PrimalEditor/` — frozen WPF editor, reference only.
- `Tools/` — CI, lint, Windows VM, compile-database and source-check scripts.

## Building

### Linux

Need clang, GCC, CMake + Ninja, SDL3, Vulkan headers/loader/validation (lavapipe for tests), DXC and SPIR-V tools.

```sh
cmake --preset linux-debug
cmake --build --preset linux-debug
x64/Debug/UnitTests
x64/Debug/EngineTest
```

Presets: `linux-debug`, `linux-release` (clang), `linux-gcc-debug`, `linux-gcc-release`; sanitizer and TSan presets are in `CMakePresets.json`. See the wiki [Building and testing](https://forgejo.unflavoredmeson.com/UnflavoredMeson/Primal_Plus_Plus/wiki/BuildingAndTesting) for details.

### Windows

Open `Primal.slnx` in Visual Studio/Rider with MSVC and x64. Configurations: `Debug`, `Release`, `DebugEditor`, `ReleaseEditor` (`Editor` ones are for the frozen WPF editor). `VULKAN_SDK` is needed for ContentTools and `PrimalImport`; `GetDXC.ps1 <folder>` downloads DXC. Dependencies are fetched by `msbuild/PrimalDependencies.targets`.

### Test assets

`EngineTestAssets` imports `EngineTest/TestAssets.import` from local source assets when `PRIMAL_TEST_ASSET_SOURCES` is set, or downloads the hash-pinned finished-asset archive otherwise. Generated `assets/` files are build outputs, not source.

## License

MIT. Third-party licenses are in `Licenses/`; downloaded dependencies are pinned by SHA-256 in the build files.
