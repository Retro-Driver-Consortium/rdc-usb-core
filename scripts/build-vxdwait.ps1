# build-vxdwait.ps1 - the test images of tests\vxdwait: RDCVWT.386, RDCVWS.386 and RDCVWN.386,
# the test VxD that reads the VxD helpers' waits and stalls on Windows 3.0, 3.1,
# 95 and 98 SE (design record 0035, section 13, questions 1218 to 1221; roadmap
# task 8.5). Test images only: no release holds them.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build-vxdwait.ps1
#       [-Out <dir>]
#
# 1. the include: scripts\vxdh-services.py kitinc writes vxdsvc.inc from the
#    Windows 3.1 kit's tables (its 386\INCLUDE folder, VMM.INC, VTD.INC and
#    VPICD.INC held to their SHA-256), every row of hostlib\vxd\services.txt
#    checked against the kit first (question 1218)
# 2. hostlib\vxd's .c files and tests\vxdwait\rdcvwt.c compiled by Open Watcom 2's
#    wcc386 with the options of scripts\build-vxdh.ps1 and RDCV_WIN3, warnings as
#    errors; rdcvwt.c a second time with RDCVWT_SYSTIME for RDCVWS.386, and a third
#    with RDCVWT_NOTSC for RDCVWN.386 (question 1302)
# 3. hostlib\vxd's .asm files and tests\vxdwait\rdcvwent.asm assembled by NASM as
#    -f obj with RDCV_WIN3
# 4. each image linked by wlink as "format windows vxd", a static VxD, the entry
#    object first, its DDB exported as ordinal 1; no library
# 5. each image given the layout the Windows 3.x loader reads (its data pages on
#    512-byte boundaries, the preload count, the entry's flags) by the local
#    scripts\fixvxd.py (docs/legal-provenance.md).
#
# Each kit has an environment variable and a fallback in tools\.
# WATCOM (tools\watcom), RDCU_NASM (tools\nasm\nasm.exe), RDCU_WIN31DDK
# (tools\win31ddk, the Windows 3.1 DDK whose WIN31\DDK\386\INCLUDE holds the three
# files) and Python 3 on PATH. Output: out\vxdwait\RDCVWT.386, RDCVWS.386 and RDCVWN.386, with each one's size and
# SHA-256 in out\vxdwait\images.txt; the objects, the include, the link files and
# the maps in out\vxdwait\obj. Exit 0 when the three images were made.
#
# Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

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
if (-not $env:RDCU_WIN31DDK) { $kitDir = Join-Path $Root "tools\win31ddk"; if (Test-Path -LiteralPath $kitDir) { $env:RDCU_WIN31DDK = $kitDir } }
if ($Out -eq "") { $Out = Join-Path $Root "out\vxdwait" }
$vxd = Join-Path $Root "hostlib\vxd"
$test = Join-Path $Root "tests\vxdwait"

function Stop-Build([string]$Msg) {
    Write-Host "FAIL $Msg"
    exit 1
}

if (-not $env:WATCOM) { Stop-Build "WATCOM is not set (Open Watcom 2's install folder) and tools\watcom is absent" }
$wbin = Join-Path $env:WATCOM "binnt64"
if (-not (Test-Path -LiteralPath (Join-Path $wbin "wcc386.exe"))) { $wbin = Join-Path $env:WATCOM "binnt" }
$wcc = Join-Path $wbin "wcc386.exe"
$wlink = Join-Path $wbin "wlink.exe"
if (-not (Test-Path -LiteralPath $wcc) -or -not (Test-Path -LiteralPath $wlink)) { Stop-Build "no wcc386.exe and wlink.exe under $($env:WATCOM)" }
if (-not $env:RDCU_NASM -or -not (Test-Path -LiteralPath $env:RDCU_NASM)) { Stop-Build "RDCU_NASM does not name nasm.exe and tools\nasm\nasm.exe is absent" }
if (-not $env:RDCU_WIN31DDK) { Stop-Build "RDCU_WIN31DDK is not set (the Windows 3.1 DDK) and tools\win31ddk is absent" }
$kitInc = Join-Path $env:RDCU_WIN31DDK "WIN31\DDK\386\INCLUDE"
if (-not (Test-Path -LiteralPath $kitInc -PathType Container)) { Stop-Build "no WIN31\DDK\386\INCLUDE under $($env:RDCU_WIN31DDK)" }
$fixvxd = Join-Path $PSScriptRoot "fixvxd.py"
$python = Get-Command python -ErrorAction SilentlyContinue
if ($null -eq $python) { Stop-Build "python (Python 3) is not on PATH" }

$obj = Join-Path $Out "obj"
foreach ($p in @((Join-Path $Out "RDCVWT.386"), (Join-Path $Out "RDCVWS.386"), (Join-Path $Out "RDCVWN.386"),
                 (Join-Path $Out "images.txt"))) {
    if (Test-Path -LiteralPath $p) { Remove-Item -Force -LiteralPath $p }
}
if (Test-Path -LiteralPath $obj) { Remove-Item -Recurse -Force -LiteralPath $obj }
New-Item -ItemType Directory -Force -Path $obj | Out-Null

function Invoke-Tool([string]$What, [string]$Exe, [string[]]$Arguments) {
    $log = Join-Path $obj ($What + ".log")
    $ErrorActionPreference = "Continue"
    & $Exe @Arguments *> $log
    $rc = $LASTEXITCODE
    $ErrorActionPreference = "Stop"
    $text = @(Get-Content -LiteralPath $log)
    if ($rc -ne 0) {
        $text | Select-Object -First 20 | ForEach-Object { Write-Host "   $_" }
        Stop-Build "$What`: exit $rc"
    }
    return $text
}

# ---- 1. the include, from the Windows 3.1 kit ---------------------------------------
$inc = Join-Path $obj "vxdsvc.inc"
Invoke-Tool "kitinc" $python.Source @("-B", (Join-Path $Root "scripts\vxdh-services.py"), "kitinc", "--win31", $kitInc, $inc) | Out-Null
Write-Host "OK the include from the Windows 3.1 kit's tables"

# ---- 2. and 3. the compiles ------------------------------------------------------------
$oldInc = $env:INCLUDE
$env:INCLUDE = ""
$cf = @("-q", "-bt=windows", "-mf", "-s", "-zl", "-ox", "-wx", "-we", "-zp4", "-ei", "-nt=_LTEXT", "-nc=CODE", "-dRDCV_WIN3",
    "-i=$vxd", "-i=$(Join-Path $env:WATCOM 'h')")
$common = @()
try {
    foreach ($u in @(Get-ChildItem -LiteralPath $vxd -Filter "*.c" | Sort-Object Name)) {
        $o = Join-Path $obj ([IO.Path]::GetFileNameWithoutExtension($u.Name) + ".obj")
        $text = @(Invoke-Tool $u.Name $wcc ($cf + @("-fo=$o", $u.FullName)))
        if ($text.Count -gt 0) { $text | ForEach-Object { Write-Host "   $_" }; Stop-Build "$($u.Name): output from wcc386" }
        $common += $o
    }
    foreach ($form in @(@{ Name = "rdcvwt"; D = @() }, @{ Name = "rdcvws"; D = @("-dRDCVWT_SYSTIME") },
                        @{ Name = "rdcvwn"; D = @("-dRDCVWT_NOTSC") })) {
        $o = Join-Path $obj ($form.Name + ".obj")
        $text = @(Invoke-Tool ($form.Name + ".c") $wcc ($cf + $form.D + @("-fo=$o", (Join-Path $test "rdcvwt.c"))))
        if ($text.Count -gt 0) { $text | ForEach-Object { Write-Host "   $_" }; Stop-Build "rdcvwt.c ($($form.Name)): output from wcc386" }
    }
    $asm = @()
    foreach ($a in @(@(Get-Item -LiteralPath (Join-Path $test "rdcvwent.asm")) + @(Get-ChildItem -LiteralPath $vxd -Filter "*.asm" | Sort-Object Name))) {
        $o = Join-Path $obj ([IO.Path]::GetFileNameWithoutExtension($a.Name) + ".obj")
        $text = @(Invoke-Tool $a.Name $env:RDCU_NASM @("-f", "obj", "-DRDCV_WIN3", "-I$obj\", "-o", $o, $a.FullName))
        if ($text.Count -gt 0) { $text | ForEach-Object { Write-Host "   $_" }; Stop-Build "$($a.Name): output from nasm" }
        $asm += $o
    }
} finally {
    $env:INCLUDE = $oldInc
}
Write-Host "OK every unit compiled and assembled, no warning"

# ---- 4. and 5. the links ----------------------------------------------------------------
$lines = @()
foreach ($image in @("RDCVWT", "RDCVWS", "RDCVWN")) {
    $path = Join-Path $Out "$image.386"
    # each path quoted in the link file, so that one with a space stays one name
    $lnk = @("format windows vxd", "name '$path'",
        "option nodefaultlibs, quiet, offset=0, map='$(Join-Path $obj ($image + '.map'))'",
        "option description '$image test of the VxD helpers waits'",
        "segment _LTEXT preload nondiscardable", "segment _LDATA preload nondiscardable",
        "export RDCVWT_DDB.1")
    # the entry object first: its _BSS label opens the group's uninitialized data
    foreach ($o in @($asm[0], (Join-Path $obj ($image.ToLowerInvariant() + ".obj"))) + $common + @($asm | Select-Object -Skip 1)) {
        $lnk += "file '$o'"
    }
    $lnkPath = Join-Path $obj ($image + ".lnk")
    $lnk | Set-Content -Encoding ASCII -LiteralPath $lnkPath
    Invoke-Tool ($image + "-link") $wlink @("@$lnkPath") | Out-Null
    if (-not (Test-Path -LiteralPath $path)) { Stop-Build "wlink made no $image.386" }
    Invoke-Tool ($image + "-fixvxd") $python.Source @("-B", $fixvxd, $path) | Out-Null
    $hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $path).Hash.ToLowerInvariant()
    $line = "$image.386 $((Get-Item -LiteralPath $path).Length) bytes SHA-256 $hash"
    Write-Host "OK $line"
    $lines += $line
}
$lines | Set-Content -Encoding ASCII -LiteralPath (Join-Path $Out "images.txt")
Write-Host "tests\vxdwait: the three images made"
exit 0
