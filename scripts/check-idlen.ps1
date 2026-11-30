# check-idlen.ps1 - the identifier lengths each compiler treats as
# significant, found with the compilers and held against the sources
# (roadmap task 6.4; design record 0002, section 7: "checked with the
# compilers rather than assumed").
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\check-idlen.ps1
#       [-Kit msvc6,wdk71,ow] [-Out <dir>]
#
# For each length L of a ladder, a probe unit defines two functions with
# external linkage whose names are L characters long and differ only in the
# last, and calls each; it is compiled with the flags scripts\build-usb.ps1
# uses and linked into an image with no entry and no library, as that
# script links the core. A compiler or linker that keeps only the first
# L - 1 characters sees one name defined twice and fails; one that keeps L
# passes. A rung also counts as failed when the compiler warns of the name
# (Open Watcom's W133, "Symbol name truncated", after which it goes on) or
# either name is less than whole in the object. The length a toolchain keeps is the longest rung that passed
# below the first that failed (the top of the ladder when none failed).
#
#   msvc6  MSVC 6.0's cl and link, x86, -Gz (stdcall, so each name is
#          decorated as _Name@0): the compiler of the NT 4.0 and Windows
#          2000 DDK builds, which give it headers only
#   wdk71  WDK 7.1's amd64 cl and link
#   ow     Open Watcom 2's wcc386 and wlink
#
# The sources: the longest identifier in the code of any .c or .h under
# src/, comments and string literals taken out. The check
# fails when a toolchain keeps fewer characters than that, or when a kit is
# not found. Kits by environment variable, as scripts\build-usb.ps1 takes
# them: RDCU_MSVC6, RDCU_WDK71, WATCOM.
#
# Exit 0 when every toolchain keeps every identifier whole; 1 otherwise.

[CmdletBinding()]
param(
    [ValidateSet("msvc6", "wdk71", "ow")]
    [string[]]$Kit = @("msvc6", "wdk71", "ow"),
    [string]$Out = ""
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version 2.0
$Root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot "..")).Path
# Kits: a variable that is set wins; else the kit linked into tools\ (docs\build-and-test.md).
if (-not $env:RDCU_MSVC6) { foreach ($kitName in @("MSVC600", "msvc6")) { $kitDir = Join-Path $Root "tools\$kitName"; if (Test-Path -LiteralPath (Join-Path $kitDir "VC98\BIN\CL.EXE")) { $env:RDCU_MSVC6 = $kitDir; break } } }
if (-not $env:WATCOM) { $kitDir = Join-Path $Root "tools\watcom"; if (Test-Path -LiteralPath $kitDir) { $env:WATCOM = $kitDir } }
if (-not $env:RDCU_WDK71) { $kitDir = Join-Path $Root "tools\WinDDK71"; if (Test-Path -LiteralPath (Join-Path $kitDir "bin\x86\amd64\cl.exe")) { $env:RDCU_WDK71 = $kitDir } }
if ($Out -eq "") { $Out = Join-Path $Root "out\idlen" }
$Ladder = @(31, 32, 63, 64, 127, 128, 200, 247, 248, 251, 252, 253, 254, 255, 256, 511, 512, 1024)

# The longest identifier of the sources.
$longest = ""
$longestAt = ""
# Comments, string literals and character literals: not code.
$NotCode = '/\*.*?\*/|//[^\n]*|"(\x5C.|[^"\x5C\n])*"|''(\x5C.|[^''\x5C\n])*'''
foreach ($f in (Get-ChildItem -LiteralPath (Join-Path $Root "src") -Recurse -File | Where-Object { $_.Extension -eq ".c" -or $_.Extension -eq ".h" })) {
    $code = [regex]::Replace([System.IO.File]::ReadAllText($f.FullName), $NotCode, " ", "Singleline")
    foreach ($m in [regex]::Matches($code, "\b[A-Za-z_][A-Za-z0-9_]*")) {
        if ($m.Value.Length -gt $longest.Length) {
            $longest = $m.Value
            $longestAt = $f.FullName.Substring($Root.Length + 1)
        }
    }
}

function Get-Tool([string]$K) {
    switch ($K) {
        "msvc6" {
            if (-not $env:RDCU_MSVC6) { return $null }
            $m = $env:RDCU_MSVC6
            return @{ Cl = (Join-Path $m "VC98\BIN\CL.EXE"); Path = "$m\VC98\BIN;$m\Common\MSDev98\Bin"
                Cc = @("-nologo", "-c", "-W3", "-Gz", "-Zl", "-Oxs"); Obj = { param($o) "-Fo$o" }
                Link = (Join-Path $m "VC98\BIN\LINK.EXE"); Machine = "-machine:i386" }
        }
        "wdk71" {
            if (-not $env:RDCU_WDK71) { return $null }
            $w = $env:RDCU_WDK71
            return @{ Cl = (Join-Path $w "bin\x86\amd64\cl.exe"); Path = "$w\bin\x86\amd64;$w\bin\x86"
                Cc = @("-nologo", "-c", "-W3", "-Zl", "-GS-", "-D_AMD64_", "-D_WIN64"); Obj = { param($o) "-Fo$o" }
                Link = (Join-Path $w "bin\x86\amd64\link.exe"); Machine = "-machine:amd64" }
        }
        "ow" {
            if (-not $env:WATCOM) { return $null }
            $bin = Join-Path $env:WATCOM "binnt64"
            if (-not (Test-Path -LiteralPath (Join-Path $bin "wcc386.exe"))) { $bin = Join-Path $env:WATCOM "binnt" }
            return @{ Cl = (Join-Path $bin "wcc386.exe"); Path = $bin
                Cc = @("-zq", "-w3", "-bt=nt", "-zl", "-s", "-ox"); Obj = { param($o) "-fo=$o" }
                Link = (Join-Path $bin "wlink.exe"); Machine = "" }
        }
    }
}

function Test-Rung($Tool, [int]$L, [string]$Dir) {
    # Two names of length L that differ in the last character only.
    $stem = "I" + ("d" * ($L - 2))
    $a = $stem + "a"
    $b = $stem + "b"
    $src = Join-Path $Dir "probe$L.c"
    $obj = Join-Path $Dir "probe$L.obj"
    $img = Join-Path $Dir "probe$L.dll"
    $log = Join-Path $Dir "probe$L.log"
    $text = "int $a(void);`r`nint $b(void);`r`nint $a(void) { return 1; }`r`nint $b(void) { return 2; }`r`nint Probe(void) { return $a() + $b(); }`r`n"
    [System.IO.File]::WriteAllText($src, $text)
    foreach ($p in @($obj, $img)) { if (Test-Path -LiteralPath $p) { Remove-Item -LiteralPath $p -Force } }
    $ErrorActionPreference = "Continue"
    & $Tool.Cl @($Tool.Cc + @((& $Tool.Obj $obj), $src)) *> $log
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $obj)) { return "compile fails" }
    # Open Watcom truncates a long name with a warning (W133) and goes on;
    # a warning is taken as a name not kept, and each name must stand whole
    # in the object, as its symbol.
    if (@(Get-Content -LiteralPath $log | Where-Object { $_ -match "warning" }).Count -gt 0) { return "compile warns" }
    $objText = [System.Text.Encoding]::ASCII.GetString([System.IO.File]::ReadAllBytes($obj))
    if ($objText.IndexOf($a, [System.StringComparison]::Ordinal) -lt 0 -or $objText.IndexOf($b, [System.StringComparison]::Ordinal) -lt 0) { return "not whole in the object" }
    if ($Tool.Machine -eq "") {
        & $Tool.Link @("option", "quiet", "system", "nt_dll", "name", $img, "file", $obj) *>> $log
    } else {
        & $Tool.Link @("-nologo", "-dll", "-noentry", "-nodefaultlib", $Tool.Machine, "-out:$img", $obj) *>> $log
    }
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $img)) { return "link fails" }
    return "kept"
}

$bad = $false
$rows = @()
foreach ($k in $Kit) {
    $tool = Get-Tool $k
    if ($null -eq $tool -or -not (Test-Path -LiteralPath $tool.Cl) -or -not (Test-Path -LiteralPath $tool.Link)) {
        Write-Host "kit $k`: not found (its environment variable, above)"
        $bad = $true
        continue
    }
    $dir = Join-Path $Out $k
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    $oldPath = $env:PATH; $oldInc = $env:INCLUDE; $oldLib = $env:LIB
    $env:PATH = "$($tool.Path);$oldPath"; $env:INCLUDE = ""; $env:LIB = ""
    $kept = 0
    $firstLost = ""
    try {
        foreach ($L in $Ladder) {
            $r = Test-Rung $tool $L $dir
            if ($r -ne "kept") { $firstLost = "$L ($r)"; break }
            $kept = $L
        }
    } finally {
        $env:PATH = $oldPath; $env:INCLUDE = $oldInc; $env:LIB = $oldLib
    }
    $keptText = if ($firstLost -eq "") { "at least $kept (the top of the ladder)" } else { "$kept; not $firstLost" }
    $verdict = if ($kept -ge $longest.Length) { "ok" } else { $bad = $true; "SHORTER THAN THE SOURCES" }
    $rows += ("  {0,-6} names kept apart up to {1}: {2}" -f $k, $keptText, $verdict)
}

Write-Host ("longest identifier under src\: {0} characters ({1}, {2})" -f $longest.Length, $longest, $longestAt)
foreach ($r in $rows) { Write-Host $r }
if ($bad) { exit 1 }
exit 0
