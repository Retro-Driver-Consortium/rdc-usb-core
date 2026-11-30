# check-text.ps1 - the text check (roadmap task 0.3): every tracked file,
# and every file not yet added that .gitignore does not exclude, is ASCII
# with CRLF line endings, with no control byte other than TAB, CR and LF
# (AGENTS.md, "Commits and tracked text").
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\check-text.ps1
#       [-Root <tree>]
#
# The approach is rdc-usb-windows's scripts\check-text.ps1, written again
# here: one function over a file's bytes that names each fault with its
# offset, line and column, proved by cases in memory on every run before
# any file is read. The bytes of
# the working tree are read, the bytes the compilers read; a checkout that
# writes LF endings fails here.
#
# Exit 0 when every file is clean; 1 otherwise.

[CmdletBinding()]
param(
    [string]$Root = ""
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version 2.0
if ($Root -eq "") { $Root = Join-Path $PSScriptRoot ".." }
$Root = (Resolve-Path -LiteralPath $Root).Path

function Find-ByteFaults {
    # The faults of one file's bytes, each as "what at offset N (line L,
    # column C)". Lines and columns count from 1; a column counts bytes.
    param([byte[]]$Data)
    $found = New-Object System.Collections.Generic.List[string]
    $line = 1
    $lineStart = 0
    $n = $Data.Length
    for ($i = 0; $i -lt $n; $i++) {
        $b = [int]$Data[$i]
        $what = $null
        if ($b -ge 0x80) {
            $what = "byte 0x{0:X2}, not ASCII" -f $b
        } elseif ($b -eq 0x0D) {
            if ($i + 1 -ge $n -or $Data[$i + 1] -ne 0x0A) { $what = "CR not followed by LF" }
        } elseif ($b -eq 0x0A) {
            if ($i -eq 0 -or $Data[$i - 1] -ne 0x0D) { $what = "LF not preceded by CR" }
        } elseif ($b -eq 0x7F -or ($b -lt 0x20 -and $b -ne 0x09)) {
            $what = "control byte 0x{0:X2}" -f $b
        }
        if ($null -ne $what) {
            $found.Add(("{0} at offset {1} (line {2}, column {3})" -f $what, $i, $line, ($i - $lineStart + 1)))
        }
        if ($b -eq 0x0A) { $line++; $lineStart = $i + 1 }
    }
    return ,$found.ToArray()
}

# The detector's cases: what it must pass and what it must catch, each with
# the number of faults expected. A detector whose catching has not been seen
# to work proves nothing by finding a tree clean.
$cases = @(
    @{ What = "CRLF text with a TAB"; Bytes = @(0x41, 0x09, 0x42, 0x0D, 0x0A); Faults = 0 },
    @{ What = "an empty file"; Bytes = @(); Faults = 0 },
    @{ What = "a last line with no line end"; Bytes = @(0x41, 0x0D, 0x0A, 0x42); Faults = 0 },
    @{ What = "an LF alone"; Bytes = @(0x41, 0x0A, 0x42); Faults = 1 },
    @{ What = "an LF first in the file"; Bytes = @(0x0A); Faults = 1 },
    @{ What = "a CR alone"; Bytes = @(0x41, 0x0D, 0x42); Faults = 1 },
    @{ What = "a CR last in the file"; Bytes = @(0x41, 0x0D); Faults = 1 },
    @{ What = "a byte of 0x80"; Bytes = @(0x80); Faults = 1 },
    @{ What = "a byte of 0xFF"; Bytes = @(0x41, 0xFF); Faults = 1 },
    @{ What = "a UTF-8 en dash, three bytes"; Bytes = @(0xE2, 0x80, 0x93); Faults = 3 },
    @{ What = "a UTF-8 byte order mark"; Bytes = @(0xEF, 0xBB, 0xBF, 0x41); Faults = 3 },
    @{ What = "a NUL"; Bytes = @(0x41, 0x00); Faults = 1 },
    @{ What = "a form feed"; Bytes = @(0x0C); Faults = 1 },
    @{ What = "an ESC"; Bytes = @(0x1B); Faults = 1 },
    @{ What = "a DEL"; Bytes = @(0x7F); Faults = 1 }
)
foreach ($c in $cases) {
    $got = (Find-ByteFaults ([byte[]]$c.Bytes)).Count
    if ($got -ne $c.Faults) {
        Write-Host ("ERROR: text check self-test: {0}: {1} faults found, {2} expected. The detector is broken; nothing was checked." -f $c.What, $got, $c.Faults)
        exit 1
    }
}
$pos = (Find-ByteFaults ([byte[]](0x41, 0x0D, 0x0A, 0x42, 0x43, 0x80)))
if ($pos.Count -ne 1 -or $pos[0] -notmatch "offset 5 \(line 2, column 3\)") {
    Write-Host "ERROR: text check self-test: the place of a fault is not reported as offset 5, line 2, column 3. The detector is broken; nothing was checked."
    exit 1
}

# The files: tracked, and untracked but not ignored. A git failure stops
# the check: an empty list would read as a clean tree.
$listed = & git -C $Root ls-files -z --cached --others --exclude-standard
if ($LASTEXITCODE -ne 0) {
    Write-Host "ERROR: text check: git ls-files failed in $Root (exit $LASTEXITCODE)"
    exit 1
}
$files = @(("$listed" -split "`0") | Where-Object { $_ -ne "" } | Sort-Object -Unique)

$checked = 0
$report = New-Object System.Collections.Generic.List[string]
foreach ($rel in $files) {
    $full = Join-Path $Root $rel
    # A tracked file deleted in the working tree has no bytes to read; a
    # gitlink is a folder, checked by its own repository.
    if (-not (Test-Path -LiteralPath $full -PathType Leaf)) { continue }
    $checked++
    $faults = Find-ByteFaults ([System.IO.File]::ReadAllBytes($full))
    if ($faults.Count -eq 0) { continue }
    if ($faults.Count -le 3) {
        foreach ($f in $faults) { $report.Add("  ${rel}: $f") }
    } else {
        $report.Add(("  {0}: {1} faults; the first: {2}" -f $rel, $faults.Count, $faults[0]))
    }
}

if ($report.Count -gt 0) {
    Write-Host "ERROR: text check: these files are not ASCII with CRLF endings and no control byte but TAB, CR and LF:"
    foreach ($r in $report) { Write-Host $r }
    Write-Host "Write a non-ASCII character out in ASCII. LF endings mostly mean a file was written or checked out without CRLF."
    exit 1
}
Write-Host ("OK: text check: {0} files, ASCII with CRLF endings ({1} self-test cases)" -f $checked, ($cases.Count + 1))
exit 0
