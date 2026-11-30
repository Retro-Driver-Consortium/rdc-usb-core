# build-vxdh.ps1 - the compile check of the VxD helpers, hostlib\vxd (design
# record 0035, section 6; question 74):
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build-vxdh.ps1
#       [-Out <dir>]
#
# 1. the folder's files: every file under hostlib\ is a README.md, services.txt,
#    or a .c, .h or .asm file of hostlib\vxd that a step below builds (a .h
#    through the units that include it); any other file stops the check, as the
#    folders' step of scripts\build.ps1 does for src\
# 2. the placeholder include: scripts\vxdh-services.py gen writes vxdsvc.inc from
#    hostlib\vxd\services.txt, every symbol a placeholder value, so that the
#    assembly is checked and no object made here can pass for an image's (the
#    hosts generate their include from their kits, question 73)
# 3. each .c file compiled alone by Open Watcom 2's wcc386 with rdc-usb-windows's
#    options for its VxD objects (-bt=windows -mf -s -zl -ox -wx -we -zp4 -ei, the
#    code in _LTEXT), warnings as errors, once as a Windows 95 host builds it and
#    once with RDCV_WIN3, as a Windows 3.x host does
# 4. each .asm file assembled by NASM as -f obj, the same two ways
#
# Nothing made here is linked into an image: each host compiles the sources from
# its own pinned checkout (question 72). The kits: WATCOM (Open Watcom 2's install
# folder) and RDCU_NASM (the path of nasm.exe), as docs\build-and-test.md
# records them; a kit not named fails the check. Exit 0 when every step passed.

[CmdletBinding()]
param(
    [string]$Out = ""
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version 2.0
$Root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot "..")).Path
# Kits: a variable that is set wins; else the kit linked into tools\ (docs\build-and-test.md).
if (-not $env:WATCOM) { $kitDir = Join-Path $Root "tools\watcom"; if (Test-Path -LiteralPath $kitDir) { $env:WATCOM = $kitDir } }
if (-not $env:RDCU_NASM) { $kitDir = Join-Path $Root "tools\nasm\nasm.exe"; if (Test-Path -LiteralPath $kitDir) { $env:RDCU_NASM = $kitDir } }
if ($Out -eq "") { $Out = Join-Path $Root "out\vxdh" }
$vxd = Join-Path $Root "hostlib\vxd"

$bad = $false
function Fail([string]$Msg) {
    Write-Host "FAIL $Msg"
    $script:bad = $true
}

# ---- 1. the folder's files ------------------------------------------------------
$unbuilt = @()
foreach ($f in (Get-ChildItem -LiteralPath (Join-Path $Root "hostlib") -Recurse -File -Force)) {
    $rel = $f.FullName.Substring($Root.Length + 1)
    if ($f.Name -eq "README.md") { continue }
    if ($rel -eq "hostlib\vxd\services.txt") { continue }
    if ($f.DirectoryName -eq $vxd -and @(".c", ".h", ".asm") -contains $f.Extension.ToLowerInvariant()) { continue }
    $unbuilt += $rel
}
if ($unbuilt.Count -gt 0) {
    Write-Host "These files under hostlib\ are built by no step of this check:"
    foreach ($u in $unbuilt) { Write-Host "  $u" }
    exit 1
}
Write-Host "OK: every file under hostlib\ is built by a step of this check"

# ---- the kits --------------------------------------------------------------------
if (-not $env:WATCOM) { Write-Host "FAIL WATCOM is not set (Open Watcom 2's install folder)"; exit 1 }
$wbin = Join-Path $env:WATCOM "binnt64"
if (-not (Test-Path -LiteralPath (Join-Path $wbin "wcc386.exe"))) { $wbin = Join-Path $env:WATCOM "binnt" }
$wcc = Join-Path $wbin "wcc386.exe"
if (-not (Test-Path -LiteralPath $wcc)) { Write-Host "FAIL no wcc386.exe under $($env:WATCOM)"; exit 1 }
if (-not $env:RDCU_NASM -or -not (Test-Path -LiteralPath $env:RDCU_NASM)) {
    Write-Host "FAIL RDCU_NASM does not name nasm.exe"
    exit 1
}
$nasm = $env:RDCU_NASM
$python = (Get-Command python -ErrorAction SilentlyContinue)
if ($null -eq $python) { Write-Host "FAIL python (Python 3) is not on PATH"; exit 1 }

New-Item -ItemType Directory -Force -Path $Out | Out-Null

# ---- 2. the placeholder include -----------------------------------------------------
& $python.Source -B (Join-Path $Root "scripts\vxdh-services.py") gen (Join-Path $Out "vxdsvc.inc")
if ($LASTEXITCODE -ne 0) { Write-Host "FAIL the placeholder include"; exit 1 }

# ---- 3. and 4. the compiles -----------------------------------------------------------
$oldInc = $env:INCLUDE
$env:INCLUDE = ""
try {
    foreach ($form in @(@{ Name = "win95"; C = @(); A = @() }, @{ Name = "win3"; C = @("-dRDCV_WIN3"); A = @("-DRDCV_WIN3") })) {
        $dir = Join-Path $Out $form.Name
        New-Item -ItemType Directory -Force -Path $dir | Out-Null
        foreach ($u in @(Get-ChildItem -LiteralPath $vxd -Filter "*.c" | Sort-Object Name)) {
            $obj = Join-Path $dir ([IO.Path]::GetFileNameWithoutExtension($u.Name) + ".obj")
            $log = Join-Path $dir ($u.Name + ".log")
            $ErrorActionPreference = "Continue"
            & $wcc -q -bt=windows -mf -s -zl -ox -wx -we -zp4 -ei -nt=_LTEXT -nc=CODE @($form.C) "-i=$vxd" "-fo=$obj" $u.FullName *> $log
            $rc = $LASTEXITCODE
            $ErrorActionPreference = "Stop"
            $text = @(Get-Content -LiteralPath $log)
            if ($rc -ne 0 -or -not (Test-Path -LiteralPath $obj) -or $text.Count -gt 0) {
                Fail "$($form.Name) $($u.Name): wcc386 exit $rc, $($text.Count) lines of output"
                $text | Select-Object -First 15 | ForEach-Object { Write-Host "   $_" }
            } else {
                Write-Host "OK $($form.Name) $($u.Name): compiled alone, no warning"
            }
        }
        foreach ($a in @(Get-ChildItem -LiteralPath $vxd -Filter "*.asm" | Sort-Object Name)) {
            $obj = Join-Path $dir ([IO.Path]::GetFileNameWithoutExtension($a.Name) + ".obj")
            $log = Join-Path $dir ($a.Name + ".log")
            $ErrorActionPreference = "Continue"
            & $nasm -f obj @($form.A) "-I$Out\" -o $obj $a.FullName *> $log
            $rc = $LASTEXITCODE
            $ErrorActionPreference = "Stop"
            $text = @(Get-Content -LiteralPath $log)
            if ($rc -ne 0 -or -not (Test-Path -LiteralPath $obj) -or $text.Count -gt 0) {
                Fail "$($form.Name) $($a.Name): nasm exit $rc, $($text.Count) lines of output"
                $text | Select-Object -First 15 | ForEach-Object { Write-Host "   $_" }
            } else {
                Write-Host "OK $($form.Name) $($a.Name): assembled, no warning"
            }
        }
    }
} finally {
    $env:INCLUDE = $oldInc
}
if ($bad) { exit 1 }
Write-Host "hostlib\vxd: every unit compiled and assembled both ways"
exit 0
