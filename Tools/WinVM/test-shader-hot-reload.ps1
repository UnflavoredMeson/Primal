param([int]$RunSeconds = 150)

$source = (Resolve-Path "EngineTest\TestShader.hlsl").Path
$originalBytes = [System.IO.File]::ReadAllBytes($source)
$engineSource = (Resolve-Path "Engine\Graphics\Shaders\PostProcess.hlsl").Path
$engineOriginalBytes = [System.IO.File]::ReadAllBytes($engineSource)
$repoRoot = (Resolve-Path ".").Path
$debugOutput = Join-Path $repoRoot "x64\Debug"
$appLogPath = Join-Path $debugOutput "EngineTest.log"
$runId = [guid]::NewGuid().ToString("N")
$stderrLogPath = Join-Path $debugOutput "HotReloadLive-$runId.stderr.log"
$capturedLogPath = Join-Path $debugOutput "HotReloadLive-$runId.log"
$previousLogPath = $null
if (Test-Path $appLogPath) {
    $previousLogPath = "$appLogPath.before-hot-reload-$runId"
    Move-Item $appLogPath $previousLogPath
}

$editJob = Start-Job -ArgumentList $source, $originalBytes, $engineSource, $appLogPath -ScriptBlock {
    param($source, $originalBytes, $engineSource, $appLogPath)

    $encoding = [System.Text.UTF8Encoding]::new($false)
    $restored = $false
    try {
        Start-Sleep -Seconds 8
        $engineText = [System.IO.File]::ReadAllText($engineSource)
        $engineMarker = '#include "Common.hlsli"'
        if (-not $engineText.Contains($engineMarker)) {
            Write-Output "ERROR: expected PostProcess.hlsl marker was not found"
            return
        }
        [System.IO.File]::WriteAllText($engineSource, $engineText.Replace($engineMarker, "$engineMarker // engine-reload-smoke"), $encoding)
        Start-Sleep -Seconds 10
        Write-Output "PASS: PostProcess.hlsl edit submitted for engine-shader reload"

        $text = [System.IO.File]::ReadAllText($source)
        $originalConstant = "const static float Inv255 = 1.f / 255.f;"
        if (-not $text.Contains($originalConstant)) {
            Write-Output "ERROR: expected source constant was not found"
            return
        }
        $text = $text.Replace($originalConstant, "const static float Inv255 = 1.f / 254.f;")
        [System.IO.File]::WriteAllText($source, $text, $encoding)
        Start-Sleep -Seconds 7
        Write-Output "PASS: valid pack edit reloaded"

        $text = [System.IO.File]::ReadAllText($source).Replace("float3 color = 0;", "float3 color = ;")
        [System.IO.File]::WriteAllText($source, $text, $encoding)
        Start-Sleep -Seconds 7
        Write-Output "PASS: invalid HLSL was rejected without pipeline rebuild"

        $text = $text.Replace("float3 color = ;", "float3 color = 0;")
        [System.IO.File]::WriteAllText($source, $text, $encoding)
        Start-Sleep -Seconds 7

        for ($value = 253; $value -ge 244; --$value) {
            $text = [System.IO.File]::ReadAllText($source)
            $pattern = [regex]::new("const static float Inv255 = 1\.f / [0-9]+\.f;")
            $text = $pattern.Replace($text, "const static float Inv255 = 1.f / $value.f;", 1)
            [System.IO.File]::WriteAllText($source, $text, $encoding)
            Start-Sleep -Seconds 7
        }

        Write-Output "PASS: ten consecutive pack edits rebuilt pipelines"
        $restored = $true
    }
    finally {
        if (-not $restored) {
            [System.IO.File]::WriteAllBytes($source, $originalBytes)
        }
    }
}

try {
    Invoke-GuiProgram -Path "x64\Debug\EngineTest.exe" -Seconds $RunSeconds -Log $stderrLogPath -Environment @{ PRIMAL_GRAPHICS = "d3d12" }
    Wait-Job $editJob | Out-Null
    $results = Receive-Job $editJob
    $results | ForEach-Object { Write-Host $_ }
    if ($editJob.State -ne "Completed" -or $results -notcontains "PASS: PostProcess.hlsl edit submitted for engine-shader reload" -or
        $results -notcontains "PASS: valid pack edit reloaded" -or
        $results -notcontains "PASS: invalid HLSL was rejected without pipeline rebuild" -or
        $results -notcontains "PASS: ten consecutive pack edits rebuilt pipelines") {
        throw "The hot-reload smoke test did not complete successfully."
    }
    $log = $null
    for ($attempt = 0; $attempt -lt 50; ++$attempt) {
        try {
            $log = [System.IO.File]::ReadAllText($appLogPath)
            break
        }
        catch [System.IO.IOException] {
            Start-Sleep -Milliseconds 200
        }
    }
    if ($null -eq $log) {
        throw "EngineTest.log remained locked after EngineTest exited."
    }
    Write-Output $log
    $pipelineCounts = [regex]::Matches($log, "Reloaded engine shaders and rebuilt (\d+) material pipelines") |
        ForEach-Object { $_.Groups[1].Value } |
        Select-Object -Unique
    if ($pipelineCounts.Count -ne 1 -or [int]$pipelineCounts[0] -eq 0) {
        throw "The material PSO rebuild count changed or no material pipelines were rebuilt."
    }
    $engineReloadCount = [regex]::Matches($log, "Engine shader hot reload succeeded").Count
    $packReloadCount = [regex]::Matches($log, "Shader pack hot reload succeeded").Count
    if ($engineReloadCount -lt 1 -or $packReloadCount -lt 12 -or $log -notmatch "Shader hot reload failed") {
        throw "The WARP log shows $engineReloadCount engine reloads and $packReloadCount pack reloads; expected at least one and twelve, plus a compile failure."
    }
    if ($LASTEXITCODE -ne 0) {
        throw "EngineTest exited with code $LASTEXITCODE."
    }
}
finally {
    if ($editJob.State -eq "Running") {
        Stop-Job $editJob
    }
    Remove-Job $editJob -Force
    [System.IO.File]::WriteAllBytes($source, $originalBytes)
    [System.IO.File]::WriteAllBytes($engineSource, $engineOriginalBytes)
    if (Test-Path $appLogPath) {
        Move-Item $appLogPath $capturedLogPath
    }
    if ($previousLogPath -and (Test-Path $previousLogPath)) {
        Move-Item $previousLogPath $appLogPath
    }
}