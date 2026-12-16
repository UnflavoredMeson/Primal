# Windows development VM

A Windows 11 VM on the Linux machine (KVM/libvirt), driven over SSH, so most Windows checks (MSVC builds and unit
tests) don't need a reboot. The helper is included in this repository; the VM already exists on the development
machine, so use the daily workflow below rather than creating another one.

**What it can't do:** anything that needs a real GPU. The VM renders in software: D3D12 through WARP, Vulkan through
lavapipe. Performance numbers, driver bugs, HDR and visual checks on real hardware still need a physical Windows
machine.

| Check | VM support |
|---|---|
| MSBuild (`Debug`, `Release`, `DebugEditor`, `ReleaseEditor`) | Visual Studio Build Tools are installed |
| `UnitTests.exe` | Console tests can run over SSH |
| D3D12 rendering | WARP software rendering; not a performance or driver check |
| Vulkan rendering | lavapipe software rendering; enable with `provision -Lavapipe` |
| GUI programs | Run in the logged-on desktop with `Invoke-Interactive` |
| Real GPU behavior, frame times, HDR | No; use physical Windows hardware |

## Host setup for a new Arch Linux machine (once, needs sudo)

1. **BIOS:** enable hardware virtualization (AMD SVM or Intel VT-x) if `/dev/kvm` is missing.
2. Packages and libvirt:

       sudo pacman -S --needed qemu-desktop libvirt virt-install virt-viewer swtpm libisoburn edk2-ovmf dnsmasq
       sudo usermod -aG libvirt $USER        # log out and in again
       sudo systemctl enable --now libvirtd.socket
       sudo virsh net-autostart default && sudo virsh net-start default

   Check: `ls /dev/kvm` and `virsh -c qemu:///system list` (no sudo) both work.

   **Host firewall:** ufw (default policy DROP for incoming and forwarded traffic, also Docker's forward policy)
   blocks the VM's DHCP request, so Windows ends up with a `169.254.x.x` address and the first logon can't download
   OpenSSH. Let libvirt's bridge through (persistent):

       sudo ufw allow in on virbr0 comment 'libvirt VMs: DHCP and DNS'
       sudo ufw route allow in on virbr0 comment 'libvirt VMs: to the internet'
       sudo ufw route allow out on virbr0 comment 'libvirt VMs: replies'

   Check after the VM is up: `virsh -c qemu:///system net-dhcp-leases default` lists it.
3. Two ISOs, anywhere (the script uploads them into libvirt's storage pool):
   - **Windows 11** x64, from Microsoft's download page (the multi-edition ISO).
   - **virtio-win** (stable), from the Fedora project's virtio-win download page: storage and network drivers and
     the guest tools.
4. **License:** the VM is a Windows install of its own. Without a key (`--product-key` left out) it installs Pro with
   Microsoft's generic install key and runs unactivated. Activating it is up to you.

## Create a VM (only when needed)

Do not run `create-vm.sh` when `primal-win11` already exists; it intentionally refuses to overwrite an existing VM.

    Tools/WinVM/create-vm.sh --windows-iso ~/Downloads/Win11.iso --virtio-iso ~/Downloads/virtio-win.iso
    Tools/WinVM/winvm.sh wait           # 20-40 minutes; watch: virt-viewer -c qemu:///system primal-win11
    Tools/WinVM/winvm.sh sync
    Tools/WinVM/winvm.sh provision      # 30-60 minutes; then "winvm.sh reboot" if it says so
    Tools/WinVM/winvm.sh assets         # the renderer test assets, 250 MB, once
    Tools/WinVM/winvm.sh provision -Lavapipe   # Vulkan in the VM (software)

Defaults: 8 vCPUs, 12 GB RAM, a 160 GB disk that grows as it fills. The host keeps its state in
`~/.local/share/primal-winvm/` (the account password for the console, the SSH key, the setup ISO).

What happens: `create-vm.sh` writes `autounattend.xml` (from the template here) onto a small ISO with
`firstlogon.ps1` and the SSH public key, and starts a UEFI + TPM 2.0 VM with the three ISOs. Windows installs on its
own, logs on as `primal` (a local administrator, logged on automatically at every boot), and `firstlogon.ps1` turns
on the OpenSSH server (shell: Windows PowerShell 5.1), the virtio guest tools, no sleep or lock screen and long
paths. `provision.ps1` then installs Git, the VS 2026 Build Tools (C++ and .NET desktop), the .NET 10 SDK, the
Vulkan SDK and Graphics Tools, excludes `C:\primal` from Defender and sets `PRIMAL_ENGINE=C:\primal\`.

## Daily use

The VM has its own copy of the tree at `C:\primal`. `winvm.sh sync` copies what git sees in the working tree
(tracked files and untracked ones that aren't ignored, so uncommitted work too) and removes what was deleted; build
output, `packages\` and the assets in the VM stay. Sync overwrites matching files in `C:\primal` and removes files
that the previous sync sent but the current working tree no longer contains. Keep edits in this checkout, not in the
VM copy.

    Tools/WinVM/winvm.sh start
    Tools/WinVM/winvm.sh wait
    Tools/WinVM/winvm.sh sync

Build all four Windows configurations and run the same `UnitTests` configurations as the Windows CI workflow:

    Tools/WinVM/winvm.sh run 'foreach ($configuration in @("Debug", "Release", "DebugEditor", "ReleaseEditor")) { Invoke-MSBuild Primal.slnx /t:Restore /p:RestorePackagesConfig=true "/p:Configuration=$configuration" /p:Platform=x64 /m /nologo /v:minimal; Invoke-MSBuild Primal.slnx "/p:Configuration=$configuration" /p:Platform=x64 /m /nologo /v:minimal }'
    Tools/WinVM/winvm.sh run 'x64\Debug\UnitTests.exe'
    Tools/WinVM/winvm.sh run 'x64\Release\UnitTests.exe'

The same, shorter: `build` and `test` print the counts and the doctest summary instead of the whole build log.

    Tools/WinVM/winvm.sh build Debug Release DebugEditor ReleaseEditor
    Tools/WinVM/winvm.sh test Debug
    Tools/WinVM/winvm.sh renderer 45      # the renderer test, the log's error count, the window captures

`renderer` runs the renderer test in the desktop session, counts the errors and warnings in its log, and saves the
render windows as `x64\Debug\window1.jpg` and `window2.jpg`. Copy them out with `fetch`:

    Tools/WinVM/winvm.sh fetch C:/winvm/../primal/x64/Debug/window1.jpg ~/window1.jpg

`Invoke-MSBuild` locates MSBuild with `vswhere` and returns a failure if MSBuild fails. The commands above match the
restore/build matrix in `.forgejo/workflows/windows.yml`; GUI and renderer checks need `Invoke-Interactive` below.

GUI programs have to run in the desktop session, not in the SSH session. `Invoke-Interactive` (in `WinVm.psm1`)
runs a command there through a one-off scheduled task, waits, and prints its output:

    Tools/WinVM/winvm.sh run 'Invoke-Interactive { $env:PRIMAL_GRAPHICS = "d3d12"; Start-Process -Wait -NoNewWindow -RedirectStandardError x64\Debug\renderer.log x64\Debug\EngineTest.exe; Get-Content x64\Debug\renderer.log }'

For a picture check without a human at the VM: `capture-render-window.ps1` starts the renderer test and saves the
first two render windows as `x64\Debug\window1.jpg` and `window2.jpg`. The test places its windows off-screen, so
the script renders them into bitmaps instead of copying the screen:

    Tools/WinVM/winvm.sh sync
    Tools/WinVM/winvm.sh run 'Invoke-Interactive { & Tools\WinVM\capture-render-window.ps1 }'

For the S4 shader hot-reload check, first sync the working tree, then run the temporary WARP edit sequence:

    Tools/WinVM/winvm.sh sync
    Tools/WinVM/winvm.sh run 'Invoke-Interactive { & Tools\WinVM\test-shader-hot-reload.ps1 }'

The script restores `EngineTest/TestShader.hlsl`, `Engine/Graphics/Shaders/PostProcess.hlsl`, and the previous
`EngineTest.log`; its captured run log is written to a unique `x64\Debug\HotReloadLive-*.log` file. It verifies an
engine-shader reload, valid and invalid pack edits, and ten repeated material-PSO rebuilds.

### Starting and stopping

The VM takes 12 GB of RAM and some CPU while it runs.

    Tools/WinVM/winvm.sh shutdown      # a normal Windows shutdown (like the power button), about a minute
    Tools/WinVM/winvm.sh status        # "shut off" when it is down

- A shut-off VM uses no CPU or RAM, only disk (the image grows as it fills, up to 160 GB).
- **Autostart is off:** the VM doesn't start with the host, also not after a reboot of Linux.
- Next time: `Tools/WinVM/winvm.sh start`, then `Tools/WinVM/winvm.sh wait` until SSH answers (about a minute).
  Windows logs on by itself.
- If Windows hangs while shutting down: `virsh -c qemu:///system destroy primal-win11` turns it off at once. Despite
  the name it deletes nothing, but it is pulling the plug: only when a shutdown doesn't finish.
- Don't shut down while `winvm.sh provision` or a build runs: it would interrupt the install or the build.

### Snapshots

The VM must be shut off. Snapshots are internal (inside the disk image) and restore in seconds:

    Tools/WinVM/winvm.sh snapshots                       # list
    Tools/WinVM/winvm.sh snapshot <name> '<description>'
    Tools/WinVM/winvm.sh revert <name>                   # back to that state; later changes are lost

## Remove a VM (destructive)

This is not part of routine use. It deletes the VM and its storage; do not run it unless you intend to start over.

    virsh -c qemu:///system destroy primal-win11
    virsh -c qemu:///system undefine primal-win11 --nvram --tpm --remove-all-storage

`--remove-all-storage` also deletes the three uploaded ISOs (`winvm-*.iso` in the default pool). The state in
`~/.local/share/primal-winvm/` stays and is reused.
