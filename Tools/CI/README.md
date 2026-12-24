# CI

Forgejo Actions runs the workflows in `.forgejo/workflows/` on pushes and manual dispatches:

- `linux.yml` runs the local jobs in `ci.sh` inside the pinned image built from `Dockerfile`. The image tag is repeated
  for each job; keep all jobs on the same Forgejo registry image.
- `windows.yml` builds the four Visual Studio configurations on a Windows host-mode runner and runs `UnitTests.exe`
  for Debug and Release. See [WindowsRunner.md](WindowsRunner.md) for its requirements.

For manual MSVC checks from Linux, use the separate [Windows development VM](../WinVM/README.md) helper.

## Run locally

Install CMake 3.28 or newer, Ninja, clang/clang-tidy/clang-format, GCC, Python 3, Git, and the SDL3 3.2-or-newer
development package. The CMake configure step downloads the pinned DirectXMath and doctest sources.

```sh
Tools/CI/ci.sh checks
Tools/CI/ci.sh build linux-debug
Tools/CI/ci.sh build linux-release
Tools/CI/ci.sh build linux-gcc-debug
Tools/CI/ci.sh build linux-gcc-release
Tools/CI/ci.sh tidy
Tools/CI/ci.sh sanitizers
```

`build` compiles the standalone headers, then runs CTest and the headless `EngineTest` entity-components test. Set
`PRIMAL_CI_JOBS` to limit parallel compilation. CTest runs with `PRIMAL_REQUIRE_GPU=1`; the CI image includes lavapipe
so Vulkan tests fail rather than silently skip when GPU support is missing.

## Build and publish the Linux image

Each Linux workflow job names the same image tag. The tag is deliberately fixed: change it whenever the image or its
toolchain changes, and publish the new tag before pushing the workflow that uses it. `Dockerfile` pins package versions
to an Arch Linux Archive snapshot so `-Werror` and clang-tidy results do not drift on rebuild. It includes the Linux
Vulkan development/runtime packages, lavapipe, validation layers, and DXC plus `spirv-tools` for compiling and
validating shader outputs.

Build the image locally with the small CI directory as its context, then run a job from the repository root:

```sh
docker build --tag primal-plus-plus-ci:2026-12-23-a --file Tools/CI/Dockerfile Tools/CI
docker run --rm --user "$(id -u):$(id -g)" --volume "$PWD:$PWD" --workdir "$PWD" \
  primal-plus-plus-ci:2026-12-23-a Tools/CI/ci.sh checks
```

`Tools/CI/publish-image.sh` builds on the Forgejo server and pushes through the local registry endpoint, avoiding the
upload limit on the public proxy. The defaults are SSH host `dev` and registry port `3000`; override them with
`PRIMAL_CI_HOST` and `PRIMAL_CI_REGISTRY_PORT`. The first push may ask for a Forgejo username and an access token with
package read/write access. To preview the commands without building or publishing:

```sh
Tools/CI/publish-image.sh --dry-run
```

After publishing, make sure the Forgejo package is readable by the Actions runner. A private or unlinked package can
make an otherwise valid workflow fail while pulling its image.