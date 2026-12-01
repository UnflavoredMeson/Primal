# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
#
# Runs once, at the first logon of the development VM (autounattend.xml, FirstLogonCommands), from the setup ISO
# that create-vm.sh made. Turns on what the host needs to reach and drive the VM: the OpenSSH server with the
# host's key, the virtio guest tools, and a desktop that never sleeps or locks. The tools come later, over SSH
# (provision.ps1). Log: C:\winvm\firstlogon.log.
param([string]$SetupDrive = 'E:')

$ErrorActionPreference = 'Continue'
New-Item -ItemType Directory -Force C:\winvm | Out-Null
Start-Transcript -Path C:\winvm\firstlogon.log -Append

# The network: private, so the firewall allows SSH from the host.
Get-NetConnectionProfile | Set-NetConnectionProfile -NetworkCategory Private

# virtio guest tools (QEMU guest agent, display and balloon drivers), from the virtio-win ISO.
$guest_tools = Get-PSDrive -PSProvider FileSystem |
    ForEach-Object { Join-Path $_.Root 'virtio-win-guest-tools.exe' } |
    Where-Object { Test-Path $_ } | Select-Object -First 1
if ($guest_tools) {
    Start-Process -Wait $guest_tools -ArgumentList '/install', '/quiet', '/norestart'
} else {
    Write-Warning 'virtio-win-guest-tools.exe not found: no guest agent (winvm.sh ip still works through DHCP).'
}

# OpenSSH server. A Feature on Demand: it is downloaded from Windows Update, so retry while the network comes up.
for ($attempt = 1; $attempt -le 10; ++$attempt) {
    $capability = Get-WindowsCapability -Online -Name 'OpenSSH.Server*'
    if ($capability.State -eq 'Installed') { break }
    Add-WindowsCapability -Online -Name $capability.Name | Out-Null
    Start-Sleep -Seconds 30
}
Set-Service sshd -StartupType Automatic
Start-Service sshd
if (-not (Get-NetFirewallRule -Name 'OpenSSH-Server-In-TCP' -ErrorAction SilentlyContinue)) {
    New-NetFirewallRule -Name 'OpenSSH-Server-In-TCP' -DisplayName 'OpenSSH Server (sshd)' -Enabled True `
        -Direction Inbound -Protocol TCP -Action Allow -LocalPort 22 | Out-Null
}
# Windows PowerShell 5.1 as the SSH shell (Tools/EditorAutomation needs 5.1).
New-ItemProperty -Path HKLM:\SOFTWARE\OpenSSH -Name DefaultShell -PropertyType String -Force `
    -Value "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe" | Out-Null

# The host's public key. The account is an administrator, and sshd reads administrators' keys from this one file,
# which only SYSTEM and Administrators may have access to.
$keys = 'C:\ProgramData\ssh\administrators_authorized_keys'
Copy-Item (Join-Path $SetupDrive 'winvm_key.pub') $keys -Force
icacls $keys /inheritance:r /grant 'Administrators:F' /grant 'SYSTEM:F' | Out-Null
Restart-Service sshd

# Never sleep, lock or blank the screen: a locked desktop stops presenting, which looks like a hang.
powercfg /change standby-timeout-ac 0
powercfg /change monitor-timeout-ac 0
powercfg /hibernate off
New-Item -Force HKLM:\SOFTWARE\Policies\Microsoft\Windows\Personalization | Out-Null
Set-ItemProperty HKLM:\SOFTWARE\Policies\Microsoft\Windows\Personalization -Name NoLockScreen -Value 1 -Type DWord
Set-ItemProperty 'HKCU:\Control Panel\Desktop' -Name ScreenSaveActive -Value '0'

# Long paths (MSBuild, NuGet).
Set-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Control\FileSystem -Name LongPathsEnabled -Value 1 -Type DWord

Set-Content C:\winvm\firstlogon.done (Get-Date -Format o)
Stop-Transcript
