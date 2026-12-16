#!/usr/bin/env bash
# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
#
# Drives the Windows development VM from the Linux host (README.md, next to this file):
#
#   winvm.sh start | shutdown | reboot | status    the VM itself
#   winvm.sh snapshots | snapshot <name> [description] | revert <name>
#                                                  snapshots of the shut-off VM (internal, in the disk image)
#   winvm.sh wait [minutes]                        until SSH answers [90]
#   winvm.sh ip                                    the VM's address
#   winvm.sh sync                                  copies the working tree to C:\primal (git's view: tracked files
#                                                  and untracked ones that aren't ignored; deletions too)
#   winvm.sh assets                                copies the renderer test assets (x64/*.model, *.texture, IBL/)
#   winvm.sh provision [args]                      runs provision.ps1 (tools; after the first sync)
#   winvm.sh run '<PowerShell>'                    runs a command in C:\primal, with WinVm.psm1 loaded; exit code
#                                                  passed on. GUI programs: wrap them in Invoke-Interactive
#   winvm.sh ssh [args]                            plain ssh to the VM
#   winvm.sh fetch <guest path> <host path>        copies a file back (logs, captures)
#   winvm.sh screenshot <file.png>                 the VM's screen (only the VM's: nothing of the host desktop)
#
# Example: build Debug and run the unit tests.
#   winvm.sh sync && winvm.sh run 'Invoke-MSBuild Primal.slnx /p:Configuration=Debug /p:Platform=x64 /m; x64\Debug\UnitTests.exe'
set -euo pipefail

readonly repo=$(cd "$(dirname "$0")/../.." && pwd)
readonly state=${XDG_DATA_HOME:-$HOME/.local/share}/primal-winvm
readonly name=${WINVM_NAME:-primal-win11}
readonly connect=qemu:///system
readonly user=primal
tmp=$(mktemp -d)
readonly tmp
trap 'rm -rf "$tmp"' EXIT

virsh_() {
    virsh -c $connect "$@"
}

vm_ip() {
    local source ip
    for source in lease agent; do
        ip=$(virsh_ domifaddr "$name" --source $source 2> /dev/null |
            awk '$3 == "ipv4" { sub(/\/.*/, "", $4); print $4; exit }')
        if [[ -n $ip ]]; then
            echo "$ip"
            return 0
        fi
    done
    echo "winvm.sh: no IP address for $name (is it running? winvm.sh status)" >&2
    return 1
}

ssh_options() {
    printf '%s\n' -i "$state/winvm_key" -o IdentitiesOnly=yes -o StrictHostKeyChecking=accept-new \
        -o "UserKnownHostsFile=$state/known_hosts" -o ConnectTimeout=10 -o ServerAliveInterval=30 -o BatchMode=yes \
        -o LogLevel=ERROR
}

vm_ssh() {
    local -a options
    mapfile -t options < <(ssh_options)
    ssh "${options[@]}" "$user@$(vm_ip)" "$@"
}

vm_scp() {
    local -a options
    mapfile -t options < <(ssh_options)
    scp -q "${options[@]}" "$@"
}

# PowerShell in the VM. The script goes as -EncodedCommand (UTF-16LE, base64), so no quoting survives two shells.
# The SSH shell is PowerShell too, and PowerShell starting powershell.exe switches the child to XML (CLIXML)
# output, which loses it: cmd /c in between, and -OutputFormat Text. LogLevel=ERROR (ssh_options) hides OpenSSH's
# post-quantum key exchange warning: Windows' OpenSSH server is older than the host's client.
vm_powershell() {
    local encoded
    # Every stream goes through Out-Default inside the block: PowerShell 5.1 holds table output back for a moment, and
    # an exit before the pipeline ends loses it; Write-Host and errors would reach a redirected stderr as CLIXML (error
# records also when they reach Out-Default, so they become text first). Everything ends up on stdout, in order.
    local script="\$ProgressPreference = 'SilentlyContinue'
\$global:LASTEXITCODE = 0
try {
    & {
$1
    } *>&1 | ForEach-Object {
        if (\$_ -is [System.Management.Automation.ErrorRecord]) { (\$_ | Out-String).TrimEnd() } else { \$_ }
    } | Out-Default
} catch {
    \$_ | Out-Default
    exit 1
}
exit \$global:LASTEXITCODE"
    encoded=$(printf '%s' "$script" | iconv -f UTF-8 -t UTF-16LE | base64 -w 0)
    vm_ssh "cmd /c powershell -NoProfile -NonInteractive -ExecutionPolicy Bypass -OutputFormat Text -EncodedCommand $encoded; exit \$LASTEXITCODE"
}

command_run() {
    vm_powershell "
\$ErrorActionPreference = 'Continue'
\$ProgressPreference = 'SilentlyContinue'
Import-Module C:\\primal\\Tools\\WinVM\\WinVm.psm1
Set-Location C:\\primal
$1"
}

command_sync() {
    # The list of files goes into the archive too (.winvm-files.txt), for the guest to see what was deleted.
    (cd "$repo" && git ls-files -co --exclude-standard | while IFS= read -r f; do
        [[ -e $f ]] && printf '%s\n' "$f"
    done) > "$tmp/.winvm-files.txt"
    tar -cf "$tmp/sync.tar" -C "$repo" -T "$tmp/.winvm-files.txt" -C "$tmp" .winvm-files.txt
    vm_ssh 'New-Item -ItemType Directory -Force C:\winvm | Out-Null'
    vm_scp "$tmp/sync.tar" "$user@$(vm_ip):C:/winvm/sync.tar"
    # The guest module may be new or changed: load it from the archive, not from C:\primal.
    vm_powershell "
New-Item -ItemType Directory -Force C:\\primal | Out-Null
tar -xf C:\\winvm\\sync.tar -C C:\\primal Tools/WinVM/WinVm.psm1
Import-Module -Force C:\\primal\\Tools\\WinVM\\WinVm.psm1
Complete-WinVmSync"
}

command_assets() {
    (cd "$repo" && tar -cf "$tmp/assets.tar" x64/*.model x64/*.texture x64/IBL)
    vm_ssh 'New-Item -ItemType Directory -Force C:\winvm | Out-Null'
    vm_scp "$tmp/assets.tar" "$user@$(vm_ip):C:/winvm/assets.tar"
    vm_powershell "
New-Item -ItemType Directory -Force C:\\primal | Out-Null
tar -xf C:\\winvm\\assets.tar -C C:\\primal
Remove-Item C:\\winvm\\assets.tar
Write-Host 'Assets copied to C:\\primal\\x64.'"
}

# Builds the given configurations (default: Debug) and prints one line each: errors and warnings. The counts are
# what the caller needs; the build log stays in the VM.
command_build() {
    local -a configurations=("$@")
    [[ ${#configurations[@]} -eq 0 ]] && configurations=(Debug)
    local list=""
    local configuration
    for configuration in "${configurations[@]}"; do
        list+="\"$configuration\","
    done
    list=${list%,}
    command_run "
\$msbuild = & \"\${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe\" -latest -products * -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1
foreach (\$configuration in @($list)) {
    \$out = & \$msbuild Primal.slnx \"/p:Configuration=\$configuration\" /p:Platform=x64 /m /nologo /v:minimal 2>&1
    \$errors = (\$out | Select-String -Pattern ': error ', 'error C', 'error LNK' | Measure-Object).Count
    \$warnings = (\$out | Select-String -Pattern ': warning ', 'warning C', 'warning LNK' | Measure-Object).Count
    Write-Output (\"\$configuration : \$errors errors, \$warnings warnings\")
    if (\$errors -gt 0) {
        \$out | Select-String -Pattern ': error ', 'error C', 'error LNK' | Select-Object -First 10 | ForEach-Object { Write-Output \$_.Line }
    }
}"
}

# Runs the unit tests of a configuration (default: Debug) and prints the doctest summary.
command_test() {
    local configuration=${1:-Debug}
    command_run "x64\\$configuration\\UnitTests.exe" | tail -6
}

# Runs the renderer test in the desktop session for a number of seconds (default: 45), counts the errors and warnings
# in its log, and captures the render windows (x64\Debug\window1.jpg, window2.jpg) for a picture check.
command_renderer() {
    local seconds=${1:-45}
    command_run "Invoke-Interactive { Invoke-GuiProgram -Path 'x64\Debug\EngineTest.exe' -Seconds $seconds -Log 'C:\primal\x64\Debug\renderer-stderr.log' -Environment @{ PRIMAL_GRAPHICS = 'd3d12' } }"
    command_run "
\$log = 'C:\primal\x64\Debug\EngineTest.log'
Write-Output ('renderer log: ' + ((Select-String -Path \$log -Pattern '[error' -SimpleMatch | Measure-Object).Count) + ' errors, ' + ((Select-String -Path \$log -Pattern '[warning' -SimpleMatch | Measure-Object).Count) + ' warnings')"
    command_run "Invoke-Interactive { & Tools\WinVM\capture-render-window.ps1 }"
}

# QEMU hands libvirt a PPM; convert it when ImageMagick is there.
command_screenshot() {
    local out=$1
    virsh_ screenshot "$name" "$tmp/screen.ppm" > /dev/null
    if command -v magick > /dev/null; then
        magick "$tmp/screen.ppm" "$out"
    else
        out=${out%.*}.ppm
        cp "$tmp/screen.ppm" "$out"
    fi
    echo "$out"
}

# provision.ps1 runs as a scheduled task in the VM (Start-WinVmProvision); this follows its log until it ends, with
# a short SSH call every 20 s, so a dropped connection or this script's end doesn't stop the install.
command_provision() {
    local line=0 output status
    command_run "Start-WinVmProvision '$1'"
    while true; do
        output=$(command_run "Get-WinVmProvisionState $line" | tr -d '\r') || { sleep 20; continue; }
        status=$(grep '^STATE ' <<< "$output" | tail -1)
        grep -v '^STATE ' <<< "$output" | sed '/^$/d' || true
        line=$(awk '{ print $3 }' <<< "$status")
        case $(awk '{ print $2 }' <<< "$status") in
            0)
                # Per user, for the account the builds and the editor run as, not SYSTEM: PRIMAL_ENGINE, which the
                # editor reads from the user's variables only (MainWindow.xaml.cs).
                command_run '[Environment]::SetEnvironmentVariable("PRIMAL_ENGINE", "C:\primal\", "User")'
                echo 'Provisioning done.'
                return 0
                ;;
            1) echo 'Provisioning failed: see the log above (C:\winvm\provision.log).' >&2; return 1 ;;
        esac
        sleep 20
    done
}

command_wait() {
    local minutes=${1:-90} deadline
    deadline=$((SECONDS + minutes * 60))
    echo "Waiting up to $minutes minutes for SSH on $name..."
    until vm_ssh 'Test-Path C:\winvm\firstlogon.done' 2> /dev/null | grep -q True; do
        if ((SECONDS > deadline)); then
            echo "winvm.sh: no SSH after $minutes minutes. Look at the screen: virt-viewer -c $connect $name" >&2
            return 1
        fi
        sleep 30
    done
    echo "SSH is up: $(vm_ip)"
}

case ${1:-} in
    start) virsh_ start "$name" ;;
    shutdown) virsh_ shutdown "$name" ;;
    reboot) virsh_ reboot "$name" ;;
    status) virsh_ domstate "$name" ;;
    snapshots) virsh_ snapshot-list "$name" ;;
    snapshot)
        [[ $(virsh_ domstate "$name") == 'shut off' ]] || { echo 'winvm.sh: shut the VM down first (winvm.sh shutdown)' >&2; exit 1; }
        virsh_ snapshot-create-as "$name" "$2" --description "${3:-}" ;;
    revert)
        [[ $(virsh_ domstate "$name") == 'shut off' ]] || { echo 'winvm.sh: shut the VM down first (winvm.sh shutdown)' >&2; exit 1; }
        virsh_ snapshot-revert "$name" "$2" ;;
    ip) vm_ip ;;
    wait) shift; command_wait "$@" ;;
    ssh) shift; vm_ssh "$@" ;;
    run) shift; command_run "$*" ;;
    sync) command_sync ;;
    build) shift; command_build "$@" ;;
    test) shift; command_test "$@" ;;
    renderer) shift; command_renderer "$@" ;;
    assets) command_assets ;;
    provision) shift; command_provision "$*" ;;
    fetch) vm_scp "$user@$(vm_ip):$2" "$3" ;;
    screenshot) command_screenshot "$2" ;;
    *) sed -n '5,/^set -euo/p' "$0" | sed '$d' >&2; exit 2 ;;
esac
