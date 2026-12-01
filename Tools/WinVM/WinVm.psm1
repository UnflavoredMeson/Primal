# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
#
# Helpers inside the development VM. winvm.sh imports this module before every command it runs there, so these are
# available in "winvm.sh run '...'":
#
#   Invoke-MSBuild <args>              MSBuild, found with vswhere (Build Tools are enough)
#   Invoke-Interactive '<command>'     runs a command in the logged-on desktop session and waits for it:
#                                      windows, D3D12/Vulkan presentation and UI Automation need that session; an
#                                      SSH session has no desktop
#   Invoke-GuiProgram <exe> -Seconds n -Log f
#                                      inside Invoke-Interactive: runs a GUI program, closes its windows with
#                                      WM_CLOSE after n seconds, waits, sets $LASTEXITCODE; stderr (the log) to f
#   Complete-WinVmSync                 the guest half of "winvm.sh sync" (removes files the host no longer has)
#
# Windows PowerShell 5.1, like Tools/EditorAutomation.

$script:repo = 'C:\primal'

function Get-MSBuild {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $path = & $vswhere -latest -products * -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\MSBuild.exe' |
        Select-Object -First 1
    if (-not $path) { throw 'MSBuild not found: run "winvm.sh provision".' }
    return $path
}

function Invoke-MSBuild {
    $msbuild = Get-MSBuild
    & $msbuild @args
    if ($LASTEXITCODE) { throw "MSBuild failed with exit code $LASTEXITCODE" }
}

# Runs $Command (PowerShell) in the desktop session of the logged-on user through a one-off scheduled task, waits
# until it ends, prints what it wrote, and returns its exit code. The task runs in C:\primal. A GUI-subsystem
# program's stderr needs Start-Process -RedirectStandardError (CLAUDE.md, "Building and running").
function Invoke-Interactive {
    param(
        [Parameter(Mandatory)][string]$Command,
        [int]$TimeoutSeconds = 900
    )
    $folder = 'C:\winvm\tasks'
    New-Item -ItemType Directory -Force $folder | Out-Null
    $id = [guid]::NewGuid().ToString('N')
    $script = Join-Path $folder "$id.ps1"
    $output = Join-Path $folder "$id.log"
    $exit = Join-Path $folder "$id.exit"

    # The task's script: run the command, keep everything it writes, write its exit code last.
    @"
`$ErrorActionPreference = 'Continue'
Set-Location '$script:repo'
Import-Module '$script:repo\Tools\WinVM\WinVm.psm1'
`$code = 0
try {
    & { $Command } *>&1 | Out-File -Encoding utf8 -FilePath '$output'
    if (`$LASTEXITCODE) { `$code = `$LASTEXITCODE }
} catch {
    `$_ | Out-File -Encoding utf8 -Append -FilePath '$output'
    `$code = 1
}
Set-Content -Path '$exit' -Value `$code
"@ | Set-Content -Encoding utf8 -Path $script

    $task = "winvm-$id"
    $action = New-ScheduledTaskAction -Execute 'powershell.exe' `
        -Argument "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File `"$script`""
    # Interactive: runs in the user's desktop session, only while the user is logged on (automatic logon).
    $principal = New-ScheduledTaskPrincipal -UserId $env:USERNAME -LogonType Interactive -RunLevel Highest
    $settings = New-ScheduledTaskSettingsSet -ExecutionTimeLimit (New-TimeSpan -Seconds $TimeoutSeconds)
    Register-ScheduledTask -TaskName $task -Action $action -Principal $principal -Settings $settings | Out-Null
    try {
        Start-ScheduledTask -TaskName $task
        $deadline = (Get-Date).AddSeconds($TimeoutSeconds + 30)
        while (-not (Test-Path $exit)) {
            if ((Get-Date) -gt $deadline) { throw "Invoke-Interactive: no result after $TimeoutSeconds s" }
            Start-Sleep -Milliseconds 500
        }
        if (Test-Path $output) { Get-Content $output }
        $code = [int](Get-Content $exit | Select-Object -First 1)
    } finally {
        Unregister-ScheduledTask -TaskName $task -Confirm:$false -ErrorAction SilentlyContinue
        Remove-Item $script, $output, $exit -ErrorAction SilentlyContinue
    }
    $global:LASTEXITCODE = $code
}

# The host sent C:\winvm\sync.tar (the files of its working tree that git tracks or doesn't ignore, plus their list
# in .winvm-files.txt). Unpack it, then delete the files that the last sync sent and this one didn't: everything
# else in C:\primal (build output, packages\, the assets in x64\) was made here and stays.
function Complete-WinVmSync {
    $list = Join-Path $script:repo '.winvm-files.txt'
    $previous = if (Test-Path $list) { Get-Content $list } else { @() }
    New-Item -ItemType Directory -Force $script:repo | Out-Null
    tar -xf C:\winvm\sync.tar -C $script:repo
    if ($LASTEXITCODE) { throw "tar failed with exit code $LASTEXITCODE" }
    $current = @{}
    Get-Content $list | ForEach-Object { $current[$_] = $true }
    $removed = 0
    foreach ($file in $previous) {
        if (-not $current.ContainsKey($file)) {
            Remove-Item -Force -ErrorAction SilentlyContinue (Join-Path $script:repo $file)
            ++$removed
        }
    }
    Remove-Item C:\winvm\sync.tar
    Write-Host "Synced $($current.Count) files to $script:repo, removed $removed."
}

# Posts WM_CLOSE to every visible top-level window of a process (CLAUDE.md, "GUI tests on Windows without the
# user": a kill loses the log's queued lines). Returns how many windows it closed.
function Close-ProcessWindows {
    param([Parameter(Mandatory)][int]$ProcessId)
    if (-not ('WinVmWindows' -as [type])) {
        Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class WinVmWindows {
    private delegate bool EnumProc(IntPtr window, IntPtr parameter);
    [DllImport("user32.dll")] private static extern bool EnumWindows(EnumProc callback, IntPtr parameter);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(IntPtr window, out uint process);
    [DllImport("user32.dll")] private static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] private static extern bool PostMessage(IntPtr window, uint message, IntPtr w, IntPtr l);
    public static int Close(uint process_id) {
        int count = 0;
        EnumWindows((window, parameter) => {
            uint owner;
            GetWindowThreadProcessId(window, out owner);
            if (owner == process_id && IsWindowVisible(window)) {
                PostMessage(window, 0x0010 /* WM_CLOSE */, IntPtr.Zero, IntPtr.Zero);
                ++count;
            }
            return true;
        }, IntPtr.Zero);
        return count;
    }
}
'@
    }
    return [WinVmWindows]::Close([uint32]$ProcessId)
}

# Runs a GUI-subsystem program (an EngineTest program, the editor) for $Seconds, then closes its windows and waits
# for it to end; its stderr (the log) goes to $Log. Call it inside Invoke-Interactive: windows need the desktop.
# $Environment sets variables for the program (PRIMAL_GRAPHICS, ...). Sets $LASTEXITCODE to the program's.
function Invoke-GuiProgram {
    param(
        [Parameter(Mandatory)][string]$Path,
        [int]$Seconds = 20,
        [string]$Log = "$env:TEMP\gui-program.log",
        [hashtable]$Environment = @{}
    )
    foreach ($name in $Environment.Keys) { Set-Item "env:$name" $Environment[$name] }
    $full = (Resolve-Path $Path).Path
    $process = Start-Process -FilePath $full -WorkingDirectory (Split-Path $full) -PassThru -NoNewWindow `
        -RedirectStandardError $Log
    $null = $process.Handle # keeps the handle, so ExitCode is still readable after the process ends
    if (-not $process.WaitForExit($Seconds * 1000)) {
        $closed = Close-ProcessWindows $process.Id
        Write-Host "Closed $closed window(s) after $Seconds s."
        if (-not $process.WaitForExit(60000)) {
            $process.Kill()
            Write-Host 'Killed: the program did not end within 60 s of WM_CLOSE.'
        }
    }
    $global:LASTEXITCODE = $process.ExitCode
    Write-Host "Exit code: $($process.ExitCode)"
}

# Starts provision.ps1 as a scheduled task (SYSTEM), so the install doesn't depend on the SSH session that started
# it: Windows ends a session's processes when it disconnects, which would cut the Build Tools install off halfway.
# "winvm.sh provision" then follows C:\winvm\provision.log with Get-WinVmProvisionState.
function Start-WinVmProvision {
    param([string]$Arguments = '')
    $task = 'winvm-provision'
    if ((Get-ScheduledTask -TaskName $task -ErrorAction SilentlyContinue).State -eq 'Running') {
        Write-Host 'Provisioning is already running.'
        return
    }
    Remove-Item C:\winvm\provision.exit -ErrorAction SilentlyContinue
    $script = Join-Path $script:repo 'Tools\WinVM\provision.ps1'
    # A throw in provision.ps1 still writes the exit file. Its error goes to a file of its own: the transcript that
    # provision.ps1 started still holds provision.log open, so writing there would fail too.
    Remove-Item C:\winvm\provision.error -ErrorAction SilentlyContinue
    $command = "`$code = 1; try { & '$script' $Arguments; `$code = 0 } " +
        "catch { `$_ | Out-String | Set-Content C:\winvm\provision.error }; Set-Content C:\winvm\provision.exit `$code"
    $action = New-ScheduledTaskAction -Execute 'powershell.exe' `
        -Argument "-NoProfile -ExecutionPolicy Bypass -Command `"$command`""
    $principal = New-ScheduledTaskPrincipal -UserId 'SYSTEM' -LogonType ServiceAccount -RunLevel Highest
    $settings = New-ScheduledTaskSettingsSet -ExecutionTimeLimit (New-TimeSpan -Hours 3)
    Register-ScheduledTask -TaskName $task -Action $action -Principal $principal -Settings $settings -Force | Out-Null
    Start-ScheduledTask -TaskName $task
    Write-Host 'Provisioning started.'
}

# Prints the provision log from line $From on, then "STATE <Running|0|1> <next line>".
function Get-WinVmProvisionState {
    param([int]$From = 0)
    $log = 'C:\winvm\provision.log'
    $lines = if (Test-Path $log) { @(Get-Content $log) } else { @() }
    if ($lines.Count -gt $From) { $lines[$From..($lines.Count - 1)] }
    $state = 'Running'
    if (Test-Path C:\winvm\provision.exit) {
        $state = if ("$(Get-Content C:\winvm\provision.exit)".Trim() -eq '0') { '0' } else { '1' }
        if (Test-Path C:\winvm\provision.error) { Get-Content C:\winvm\provision.error }
    }
    "STATE $state $($lines.Count)"
}

Export-ModuleMember -Function Get-MSBuild, Invoke-MSBuild, Invoke-Interactive, Complete-WinVmSync, Close-ProcessWindows, `
    Invoke-GuiProgram, `
    Start-WinVmProvision, Get-WinVmProvisionState
