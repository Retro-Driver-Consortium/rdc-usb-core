# check-kits.ps1 - every script that takes a kit from the
# environment also looks in the repository's tools\ folder when the variable
# is not set, so the build runs where nothing is set. The kits:
#
#   RDCU_MSVC6    tools\MSVC600 or tools\msvc6
#   WATCOM        tools\watcom
#   RDCU_NASM     tools\nasm\nasm.exe
#   RDCU_NT4DDK   tools\nt4ddk (the NT 4.0 DDK's ddk folder)
#   RDCU_W2KDDK   tools\ntddk (the Windows 2000 DDK)
#   RDCU_WDK71    tools\WinDDK71
#   RDCU_WIN31DDK tools\win31ddk (the Windows 3.1 DDK, scripts\build-vxdwait.ps1)
#
# This check reads script code and fails if it reads a kit variable
# without its fallback. With -SelfTest it also exercises the fallback rules.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\check-kits.ps1 [-SelfTest]
#
# Exit 0 when every script is covered; 1 otherwise.
#
# Copyright (c) 2026 Retro Driver Consortium. Original author: Yeo Kheng Meng.

[CmdletBinding()]
param([switch]$SelfTest)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version 2.0

# A kit's fallback line, as the scripts write it.
function Kit([string]$Var) {
    return @{ Var = $Var
              Fallback = 'if \(-not \$env:' + $Var + '\)[^\n]*\$env:' + $Var + ' = \$kitDir'
              Sample = 'if (-not $env:' + $Var + ') { $kitDir = 1; $env:' + $Var + ' = $kitDir }' }
}

# Each variable, the regular expression for the text that is its fallback, and
# a sample of that text for the self-test.
$Rules = @(
    (Kit "RDCU_MSVC6"), (Kit "WATCOM"), (Kit "RDCU_NASM"), (Kit "RDCU_NT4DDK"), (Kit "RDCU_W2KDDK"), (Kit "RDCU_WDK71"), (Kit "RDCU_WIN31DDK")
)

# Text without its comment lines: a comment is no fallback.
function Get-Code([string]$Text) {
    return (($Text -split "`n") | Where-Object { $_ -notmatch '^\s*#' }) -join "`n"
}

# Returns the names of the variables that Text reads from the environment with
# no fallback.
function Get-Missing([string]$Text) {
    $code = Get-Code $Text
    $miss = @()
    foreach ($r in $Rules) {
        if ($code -match ('env:' + $r.Var + '\b') -and $code -notmatch $r.Fallback) { $miss += $r.Var }
    }
    return $miss
}

if ($SelfTest) {
    $fails = 0
    $read = { param($v) '$x = $env:' + $v }
    $all = ($Rules | ForEach-Object { (& $read $_.Var) + "`n" + $_.Sample }) -join "`n"
    if (@(Get-Missing $all).Count -ne 0) { Write-Host "check-kits.ps1: self-test: a covered text was refused"; $fails++ }
    if (@(Get-Missing 'no kit read here').Count -ne 0) { Write-Host "check-kits.ps1: self-test: a text with no kit was refused"; $fails++ }
    foreach ($r in $Rules) {
        # the text of every other rule covered; this one read, with its fallback absent,
        # then only in a comment line
        $others = ($Rules | Where-Object { $_.Var -ne $r.Var } | ForEach-Object { (& $read $_.Var) + "`n" + $_.Sample }) -join "`n"
        $bare = $others + "`n" + (& $read $r.Var)
        $got = (@(Get-Missing $bare) -join ",")
        if ($got -ne $r.Var) { Write-Host "check-kits.ps1: self-test: a missing fallback for $($r.Var) was not caught (got '$got')"; $fails++ }
        $commented = $bare + "`n# " + $r.Sample
        $got = (@(Get-Missing $commented) -join ",")
        if ($got -ne $r.Var) { Write-Host "check-kits.ps1: self-test: a fallback named in a comment was accepted for $($r.Var) (got '$got')"; $fails++ }
    }
    # a kit's assignment with no guard on its variable is no fallback: a set variable would lose
    $unguarded = (Kit "WATCOM").Sample -replace 'if \(-not \$env:WATCOM\)', 'if ($true)'
    if (@(Get-Missing ('$x = $env:WATCOM' + "`n" + $unguarded)).Count -ne 1) { Write-Host "check-kits.ps1: self-test: an unguarded assignment was accepted"; $fails++ }
    if ($fails -ne 0) { exit 1 }
    Write-Host "check-kits.ps1: self-test passed"
    exit 0
}

$Root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot "..")).Path
$bad = 0
$n = 0
$files = @(Get-ChildItem -LiteralPath $PSScriptRoot -Filter "*.ps1") + @(Get-ChildItem -LiteralPath (Join-Path $Root "tests") -Filter "*.ps1" -Recurse)
foreach ($f in $files) {
    if ($f.Name -eq "check-kits.ps1") { continue }
    $text = [System.IO.File]::ReadAllText($f.FullName)
    $miss = @(Get-Missing $text)
    $code = Get-Code $text
    foreach ($r in $Rules) { if ($code -match ('env:' + $r.Var + '\b')) { $n++; break } }
    if ($miss.Count -ne 0) { Write-Host "check-kits.ps1: $($f.Name): no fallback for $($miss -join ', ')"; $bad++ }
}
if ($bad -ne 0) { exit 1 }
Write-Host "check-kits.ps1: $n scripts read the kits, each with its fallback"
exit 0
