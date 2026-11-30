# Windows CI runner

The Windows workflow uses a Forgejo Actions runner in host mode with the label `windows`. Run one job at a time; the
four configurations are a matrix, so they build sequentially on a small VM. The workflow currently runs the
`UnitTests` console program in Debug and Release. It does not require a desktop session or GPU.

## Machine and toolchain

- Windows 11 x64 (or a supported Windows Server release), with at least 4 CPU cores and enough disk for the Windows
  SDK, Visual Studio Build Tools, restored packages, and four build configurations.
- Visual Studio 2026 Build Tools with the Desktop development with C++ workload, MSVC v145, and a Windows SDK.
- .NET 10 SDK and the .NET desktop build tools for the editor configurations in `Primal.slnx`.
- Autodesk FBX SDK 2020, because the editor configurations build `ContentTools`.
- Network access for NuGet and vcpkg package restoration (Direct3D 12/DXC and DirectXTex).
- Git for Windows with long paths enabled, and Node.js LTS for JavaScript actions such as `actions/checkout`.
- Network access to the Forgejo server and GitHub for checkout and dependency downloads.

Keep the compiler version aligned with the development machine: warnings are errors in the native projects. Take a VM
snapshot before changing the toolchain.

## Runner setup

1. Install a pinned Forgejo Runner release and register it with the Forgejo Actions runner token. Keep its configuration
   and token readable only by the runner account and administrators.
2. Configure host execution and the label expected by the workflow; set `capacity: 1` and use a short work directory
   such as `C:\ci\w` to avoid Windows path-length issues:

   ```yaml
   runner:
     capacity: 1
     labels: ["windows:host"]
   host:
     workdir_parent: C:\ci\w
   ```

3. Run the runner as a dedicated, non-administrator account. Set that account's PowerShell execution policy to
   `RemoteSigned`; the runner writes workflow steps to `.ps1` files.
4. Enable Windows long paths and exclude the runner work directory from Defender's real-time scan.
5. Before enabling the runner, use a plain PowerShell session to find MSBuild with `vswhere`, restore and build
   `Primal.slnx` in Debug and DebugEditor, then run `x64\Debug\UnitTests.exe`. The workflow repeats these builds and
   tests on every push.

The workflow writes the discovered MSBuild path to `$env:GITHUB_ENV` using .NET `AppendAllText()`; do not replace it
with `Out-File -Encoding utf8`, which can add a byte-order mark under Windows PowerShell 5.1.