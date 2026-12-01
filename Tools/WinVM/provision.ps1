# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
#
# Installs the build and test tools in the development VM. Run over SSH from the host (winvm.sh provision), as
# often as needed: every step checks first and skips what is already there. Takes 30-60 minutes the first time
# (mostly the Build Tools). Log: C:\winvm\provision.log.
#
# Same list as Tools/CI/WindowsRunner.md ("Install"). Keep the versions in step with the Windows desktop: /WX turns a
# new compiler's warnings into errors.
#
# Not installed by default (pass the switch):
#   -Lavapipe   Mesa's software Vulkan driver, so the Vulkan backend runs in the VM (unverified, see README.md).
param(
    [string]$BuildToolsUrl = 'https://aka.ms/vs/18/stable/vs_buildtools.exe',
    [string]$RepoPath = 'C:\primal',
    [switch]$Lavapipe
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue' # Invoke-WebRequest is many times slower with the progress bar.
New-Item -ItemType Directory -Force C:\winvm\downloads | Out-Null
Start-Transcript -Path C:\winvm\provision.log -Append

# Downloads into a .part file first: a download that was cut off never looks finished.
function Get-File([string]$Url, [string]$Name) {
    $path = Join-Path C:\winvm\downloads $Name
    if (-not (Test-Path $path)) {
        Write-Host "Downloading $Url"
        Invoke-WebRequest -UseBasicParsing -Uri $Url -OutFile "$path.part"
        Move-Item -Force "$path.part" $path
    }
    return $path
}

function Invoke-Installer([string]$Path, [string[]]$Arguments) {
    # A wrong link gives an HTML page with an .exe name: only run what is validly signed.
    $signature = Get-AuthenticodeSignature $Path
    if ($signature.Status -ne 'Valid') {
        Remove-Item $Path
        throw "$Path is not a validly signed program ($($signature.Status)); deleted it, check the download link"
    }
    $process = Start-Process -FilePath $Path -ArgumentList $Arguments -Wait -PassThru
    # 3010: success, a reboot is needed.
    if ($process.ExitCode -ne 0 -and $process.ExitCode -ne 3010) {
        throw "$Path failed with exit code $($process.ExitCode)"
    }
    return $process.ExitCode
}

$reboot = $false

# 1. Git for Windows (the latest release from GitHub).
if (-not (Test-Path "$env:ProgramFiles\Git\cmd\git.exe")) {
    $release = Invoke-RestMethod -UseBasicParsing https://api.github.com/repos/git-for-windows/git/releases/latest
    $asset = $release.assets | Where-Object { $_.name -match '^Git-[\d.]+-64-bit\.exe$' } | Select-Object -First 1
    Invoke-Installer (Get-File $asset.browser_download_url $asset.name) @('/VERYSILENT', '/NORESTART') | Out-Null
}
& "$env:ProgramFiles\Git\cmd\git.exe" config --system core.longpaths true

# 2. Visual Studio Build Tools: MSVC v145 + Windows 11 SDK, and the .NET desktop build tools (WPF, for the editor).
#    The editor configurations also need ATL (EngineDLL's Script.cpp: atlsafe.h).
$components = @(
    'Microsoft.VisualStudio.Workload.VCTools',
    'Microsoft.VisualStudio.Workload.ManagedDesktopBuildTools',
    'Microsoft.VisualStudio.Component.VC.ATL')
$add = $components | ForEach-Object { '--add', $_ }
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$install = if (Test-Path $vswhere) {
    & $vswhere -latest -products * -requires Microsoft.Component.MSBuild -property installationPath
}
if (-not $install) {
    $code = Invoke-Installer (Get-File $BuildToolsUrl 'vs_buildtools.exe') (
        @('--quiet', '--wait', '--norestart', '--nocache') + $add + @('--includeRecommended'))
    if ($code -eq 3010) { $reboot = $true }
} else {
    # An install from before a component was added to the list: add what is missing. With the installer that is
    # already there (the bootstrapper's "modify" exits with code 1 without saying why).
    $complete = & $vswhere -latest -products * -requires $components -property installationPath
    if (-not $complete) {
        $code = Invoke-Installer "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\setup.exe" (
            @('modify', '--installPath', "`"$install`"", '--quiet', '--norestart') + $add + @('--includeRecommended'))
        if ($code -eq 3010) { $reboot = $true }
    }
}

# 3. .NET 10 SDK, if the Build Tools didn't bring it (PrimalEditor targets net10.0-windows).
$dotnet = "$env:ProgramFiles\dotnet\dotnet.exe"
$has_net10 = (Test-Path $dotnet) -and ((& $dotnet --list-sdks) -match '^10\.')
if (-not $has_net10) {
    $script = Get-File https://dot.net/v1/dotnet-install.ps1 dotnet-install.ps1
    & $script -Channel 10.0 -InstallDir "$env:ProgramFiles\dotnet"
}

# 4. Vulkan SDK (sets VULKAN_SDK, which turns the Vulkan backend on in Engine\Vulkan.props).
if (-not [Environment]::GetEnvironmentVariable('VULKAN_SDK', 'Machine')) {
    Invoke-Installer (Get-File https://sdk.lunarg.com/sdk/download/latest/windows/vulkan-sdk.exe vulkan-sdk.exe) @(
        '--accept-licenses', '--default-answer', '--confirm-command', 'install') | Out-Null
}

# 5. Graphics Tools: the D3D12 debug layer. Without it a Debug build runs without the layer.
$graphics_tools = Get-WindowsCapability -Online -Name 'Tools.Graphics.DirectX*'
if ($graphics_tools.State -ne 'Installed') {
    Add-WindowsCapability -Online -Name $graphics_tools.Name | Out-Null
}

# 6. The repository folder: outside Defender's real-time scan (builds are several times slower otherwise), and
#    PRIMAL_ENGINE pointing at it for the editor and game projects.
New-Item -ItemType Directory -Force $RepoPath | Out-Null
Add-MpPreference -ExclusionPath $RepoPath
Add-MpPreference -ExclusionPath C:\winvm
[Environment]::SetEnvironmentVariable('PRIMAL_ENGINE', "$RepoPath\", 'Machine')

# 7. Optional: lavapipe (software Vulkan) from the mesa-dist-win project, registered as a Vulkan driver.
if ($Lavapipe) {
    $target = 'C:\winvm\mesa'
    if (-not (Test-Path "$target\x64\lvp_icd.x86_64.json")) {
        $release = Invoke-RestMethod -UseBasicParsing https://api.github.com/repos/pal1000/mesa-dist-win/releases/latest
        $asset = $release.assets | Where-Object { $_.name -match '^mesa3d-.*-release-msvc\.7z$' } | Select-Object -First 1
        $archive = Get-File $asset.browser_download_url $asset.name
        # 7-Zip archive: Windows' tar.exe (libarchive) reads 7z.
        New-Item -ItemType Directory -Force $target | Out-Null
        tar -xf $archive -C $target
    }
    $icd = Get-ChildItem $target -Recurse -Filter 'lvp_icd.x86_64.json' | Select-Object -First 1
    if (-not $icd) { throw 'lvp_icd.x86_64.json not found in the mesa-dist-win archive' }
    New-Item -Force HKLM:\SOFTWARE\Khronos\Vulkan\Drivers | Out-Null
    New-ItemProperty -Force -Path HKLM:\SOFTWARE\Khronos\Vulkan\Drivers -Name $icd.FullName `
        -PropertyType DWord -Value 0 | Out-Null
}

Write-Host ''
Write-Host 'Installed:'
& "$env:ProgramFiles\Git\cmd\git.exe" --version
if (Test-Path $vswhere) { & $vswhere -latest -products * -property catalog_productDisplayVersion }
if (Test-Path $dotnet) { & $dotnet --list-sdks }
Write-Host "VULKAN_SDK=$([Environment]::GetEnvironmentVariable('VULKAN_SDK', 'Machine'))"
if ($reboot) {
    Write-Host 'REBOOT NEEDED: run "winvm.sh reboot".'
}
Stop-Transcript
