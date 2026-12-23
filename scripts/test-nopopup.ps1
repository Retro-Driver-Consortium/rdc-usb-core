# Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.
# Build the real test entry point with a deliberately crashing body on each
# Windows host-test compiler. Observe WerFault while each child runs.
[CmdletBinding()]
param([string]$Out = "")
$ErrorActionPreference = "Stop"
$root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
. (Join-Path $PSScriptRoot "host-test-manifest.ps1")
if ($Out -eq "") { $Out = Join-Path $root "out\nopopup-proof" }
$Out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Out)
New-Item -ItemType Directory -Force $Out | Out-Null
if (-not $env:RDCU_MSVC6) { foreach ($kitName in @("MSVC600", "msvc6")) { $kitDir = Join-Path $root "tools\$kitName"; if (Test-Path -LiteralPath (Join-Path $kitDir "VC98\BIN\CL.EXE")) { $env:RDCU_MSVC6 = $kitDir; break } } }
if (-not $env:WATCOM) { $kitDir = Join-Path $root "tools\watcom"; if (Test-Path -LiteralPath $kitDir) { $env:WATCOM = $kitDir } }
if (-not $env:RDCU_WDK71) { $kitDir = Join-Path $root "tools\WinDDK71"; if (Test-Path -LiteralPath $kitDir) { $env:RDCU_WDK71 = $kitDir } }
$savedPath = $env:PATH
$savedInc = $env:INCLUDE
$savedLib = $env:LIB
$bad = $false
try {
    foreach ($kit in @("msvc6", "ow", "amd64")) {
        $dir = Join-Path $Out $kit
        New-Item -ItemType Directory -Force $dir | Out-Null
        $exe = Join-Path $dir "nopopup.exe"
        $log = Join-Path $dir "build.log"
        $src = @((Join-Path $root "tests\host\nopopup_probe.c"),
                 (Join-Path $root "tests\host\testmain.c"))
        $env:LIB = ""
        if ($kit -eq "msvc6") {
            $m = $env:RDCU_MSVC6
            $env:PATH = "$m\VC98\BIN;$m\Common\MSDev98\Bin;$savedPath"
            $env:INCLUDE = "$m\VC98\INCLUDE"
            $env:LIB = "$m\VC98\LIB"
        } elseif ($kit -eq "amd64") {
            $m = $env:RDCU_WDK71
            $env:PATH = "$m\bin\x86\amd64;$m\bin\x86;$savedPath"
            $env:INCLUDE = "$m\inc\crt;$m\inc\api"
            $env:LIB = "$m\lib\Crt\amd64;$m\lib\wnet\amd64"
        } else {
            $m = $env:WATCOM
            $bin = Join-Path $m "binnt64"
            if (-not (Test-Path (Join-Path $bin "wcl386.exe"))) { $bin = Join-Path $m "binnt" }
            $env:PATH = "$bin;$savedPath"
            $env:INCLUDE = "$m\h;$m\h\nt"
        }
        if (Test-Path -LiteralPath $exe) { Remove-Item -LiteralPath $exe }
        if ($kit -eq "ow") {
            Invoke-HostTestWcl $exe -zq -w3 -bt=nt -dmain=RdcuTestMain -dRDCU_TEST_MAIN_ARGS "-fe=$exe" "-fo=$dir\" @src *> $log
        } else {
            Invoke-HostTestCl $exe -nologo -W3 -WX -Dmain=RdcuTestMain -DRDCU_TEST_MAIN_ARGS "-Fe$exe" "-Fo$dir\" @src *> $log
        }
        if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $exe)) {
            Get-Content -LiteralPath $log
            throw "$kit proof build failed"
        }
        foreach ($mode in @("return", "crash", "abort")) {
            $seen = @{}
            $samples = 0
            $psi = New-Object System.Diagnostics.ProcessStartInfo
            Assert-HostTestManifest $Exe
            $psi.FileName = $exe
            $psi.Arguments = $mode
            $psi.UseShellExecute = $false
            $psi.CreateNoWindow = $true
            $p = [System.Diagnostics.Process]::Start($psi)
            $timer = [Diagnostics.Stopwatch]::StartNew()
            do {
                $samples++
                Get-Process WerFault* -ErrorAction SilentlyContinue | ForEach-Object { $seen[$_.Id] = $_.ProcessName }
                if ($timer.Elapsed.TotalSeconds -gt 15 -and -not $p.HasExited) { $p.Kill(); break }
            } while (-not $p.WaitForExit(10))
            $p.WaitForExit()
            $code = $p.ExitCode
            $p.Dispose()
            $ok = $seen.Count -eq 0 -and $timer.Elapsed.TotalSeconds -lt 15
            if ($mode -eq "return") { $ok = $ok -and $code -eq 37 }
            elseif ($mode -eq "crash") { $ok = $ok -and $code -ne 0 }
            else { $ok = $ok -and $code -ne 0 }
            Write-Host "$kit $mode`: exit $code, WerFault processes $($seen.Count), samples $samples, pass $ok"
            if (-not $ok) { $bad = $true }
        }
    }
} finally {
    $env:PATH = $savedPath
    $env:INCLUDE = $savedInc
    $env:LIB = $savedLib
}
if ($bad) { exit 1 }
exit 0
