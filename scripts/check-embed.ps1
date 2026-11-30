# check-embed.ps1 - the embedding check (roadmap task 0.9): an embedding
# repository's expected-commit record compared with the HEAD of its sibling
# checkout of rdc-usb-core (docs/build-and-test.md, "Embedding").
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File <core>\scripts\check-embed.ps1
#       -Record <file> [-CoreDir <dir>] [-Folders <folder>,<folder>...]
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\check-embed.ps1 -SelfTest
#
# -Record: the embedder's record, a text file of comment lines ("#") and
# blank lines with one other line, the full 40-digit commit of rdc-usb-core
# it builds against (as rdc-usb-windows's src\nt\core.commit and
# rdc-usb-dos's src\dos\core.commit are written).
#
# -CoreDir: the core's checkout; by default the checkout this script is in,
# so that an embedder calls ..\rdc-usb-core\scripts\check-embed.ps1 and
# names nothing else.
#
# -Folders: the core's folders the embedder builds from. When the core's
# HEAD is not the recorded commit, it is accepted if those folders at HEAD
# are the recorded commit's (git diff --quiet <commit> HEAD -- <folders>),
# and refused otherwise; with no -Folders only the recorded commit itself
# is accepted. Changes in the core's working tree under those folders (the
# whole tree with no -Folders) are reported as a warning and do not fail
# the check: a build of them is not one of the recorded commit, and says so.
#
# Exit 0 when the record is met; 1 otherwise. -SelfTest builds a scratch
# repository with three commits and runs the cases on it.

[CmdletBinding()]
param(
    [string]$Record = "",
    [string]$CoreDir = "",
    [string[]]$Folders = @(),
    [switch]$SelfTest
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version 2.0

function Invoke-Self {
    # This script in a process of its own: its exit code is the verdict.
    param([string[]]$Arguments)
    $ps = (Get-Process -Id $PID).Path
    # Under Windows PowerShell 5.1 a native command's standard error, when
    # redirected, becomes an error record, which Stop would throw on.
    $ErrorActionPreference = "Continue"
    $out = & $ps -NoProfile -ExecutionPolicy Bypass -File $PSCommandPath @Arguments 2>&1
    return @{ Code = $LASTEXITCODE; Text = (@($out) -join "`n") }
}

if ($SelfTest) {
    $base = Join-Path ([System.IO.Path]::GetTempPath()) ("rdcu-embed-" + [guid]::NewGuid().ToString("N"))
    $repo = Join-Path $base "core"
    New-Item -ItemType Directory -Force -Path (Join-Path $repo "src\common") | Out-Null
    New-Item -ItemType Directory -Force -Path (Join-Path $repo "docs") | Out-Null
    $failures = 0
    try {
        function G { param([string[]]$A) $o = & git -C $repo -c user.name=t -c user.email=t@t -c commit.gpgsign=false @A; if ($LASTEXITCODE -ne 0) { throw "git $($A -join ' ') failed" }; return $o }
        function Put { param([string]$Rel, [string]$Text) [System.IO.File]::WriteAllText((Join-Path $repo $Rel), $Text + "`r`n") }
        G @("init", "-q") | Out-Null
        Put "src\common\a.c" "int a;"
        Put "docs\x.md" "one"
        G @("add", "-A") | Out-Null; G @("commit", "-q", "-m", "a") | Out-Null
        $a = "$(G @('rev-parse', 'HEAD'))".Trim()
        Put "docs\x.md" "two"
        G @("commit", "-q", "-am", "b") | Out-Null
        $b = "$(G @('rev-parse', 'HEAD'))".Trim()
        Put "src\common\a.c" "int a2;"
        G @("commit", "-q", "-am", "c") | Out-Null
        $c = "$(G @('rev-parse', 'HEAD'))".Trim()
        $rec = Join-Path $base "core.commit"
        function Rec { param([string]$Body) [System.IO.File]::WriteAllText($rec, "# The commit of rdc-usb-core.`r`n`r`n$Body`r`n") }
        $cases = @(
            @{ What = "HEAD is the recorded commit"; Head = $a; Body = $a; F = @(); Code = 0; Text = "is the recorded commit" },
            @{ What = "a later HEAD, the folders unchanged"; Head = $b; Body = $a; F = @("src/common"); Code = 0; Text = "are those of" },
            @{ What = "a later HEAD with no folders named"; Head = $b; Body = $a; F = @(); Code = 1; Text = "not the recorded" },
            @{ What = "a later HEAD, the folders changed"; Head = $c; Body = $a; F = @("src/common"); Code = 1; Text = "differ" },
            @{ What = "an earlier HEAD, the folders changed"; Head = $a; Body = $c; F = @("src/common"); Code = 1; Text = "differ" },
            @{ What = "a record with two commits"; Head = $a; Body = "$a`r`n$b"; F = @(); Code = 1; Text = "one 40-digit" },
            @{ What = "a record with a short commit"; Head = $a; Body = $a.Substring(0, 12); F = @(); Code = 1; Text = "one 40-digit" },
            @{ What = "a record of a commit the checkout lacks"; Head = $a; Body = ("0" * 40); F = @("src/common"); Code = 1; Text = "does not have" }
        )
        foreach ($k in $cases) {
            G @("checkout", "-q", $k.Head) | Out-Null
            Rec $k.Body
            $argv = @("-Record", $rec, "-CoreDir", $repo)
            if ($k.F.Count -gt 0) { $argv += @("-Folders", ($k.F -join ",")) }
            $r = Invoke-Self $argv
            if ($r.Code -ne $k.Code -or $r.Text -notmatch [regex]::Escape($k.Text)) {
                Write-Host ("self-test FAILED: {0}: exit {1}, {2} expected, or no '{3}' in: {4}" -f $k.What, $r.Code, $k.Code, $k.Text, $r.Text)
                $failures++
            }
        }
        # A change in the working tree under the folders: a warning, exit 0.
        G @("checkout", "-q", $a) | Out-Null
        Rec $a
        Put "src\common\a.c" "int changed;"
        $r = Invoke-Self @("-Record", $rec, "-CoreDir", $repo, "-Folders", "src/common")
        if ($r.Code -ne 0 -or $r.Text -notmatch "WARNING") {
            Write-Host "self-test FAILED: a change in the working tree is not warned about with exit 0: exit $($r.Code): $($r.Text)"
            $failures++
        }
    } finally {
        Remove-Item -LiteralPath $base -Recurse -Force -ErrorAction SilentlyContinue
    }
    Write-Host "check-embed self-test: 9 cases, $failures failures"
    if ($failures -gt 0) { exit 1 }
    exit 0
}

if ($Record -eq "") { Write-Host "ERROR: embedding check: -Record is required"; exit 1 }
if ($CoreDir -eq "") { $CoreDir = Join-Path $PSScriptRoot ".." }
if (-not (Test-Path -LiteralPath $Record -PathType Leaf)) { Write-Host "ERROR: embedding check: no record at $Record"; exit 1 }
if (-not (Test-Path -LiteralPath $CoreDir -PathType Container)) { Write-Host "ERROR: embedding check: no core checkout at $CoreDir"; exit 1 }
$CoreDir = (Resolve-Path -LiteralPath $CoreDir).Path
# git's own messages on standard error are not this script's failure; its
# exit codes are read instead.
$ErrorActionPreference = "Continue"
# One -Folders argument may carry several, comma-separated, as a caller
# from another process passes them.
$Folders = @($Folders | ForEach-Object { $_ -split "," } | ForEach-Object { $_.Trim() } | Where-Object { $_ -ne "" })

$lines = @([System.IO.File]::ReadAllLines((Resolve-Path -LiteralPath $Record).Path) | Where-Object { $_ -notmatch "^\s*(#|$)" })
if ($lines.Count -ne 1 -or $lines[0].Trim() -notmatch "^[0-9a-f]{40}$") {
    Write-Host "ERROR: embedding check: $Record holds not one 40-digit commit (besides comment and blank lines)"
    exit 1
}
$expected = $lines[0].Trim()

$head = & git -C $CoreDir rev-parse HEAD 2>$null
if ($LASTEXITCODE -ne 0 -or -not $head) { Write-Host "ERROR: embedding check: $CoreDir is not a git checkout"; exit 1 }
$head = "$head".Trim()
$where = if ($Folders.Count -gt 0) { $Folders -join ", " } else { "the whole tree" }

if ($head -eq $expected) {
    Write-Host "OK: embedding check: rdc-usb-core at $CoreDir is the recorded commit $expected"
} else {
    & git -C $CoreDir cat-file -e "$expected^{commit}" 2>$null
    if ($LASTEXITCODE -ne 0) {
        Write-Host "ERROR: embedding check: rdc-usb-core at $CoreDir does not have the recorded commit $expected (fetch it, or check the record)"
        exit 1
    }
    if ($Folders.Count -eq 0) {
        Write-Host "ERROR: embedding check: rdc-usb-core is at $head, not the recorded commit $expected"
        exit 1
    }
    & git -C $CoreDir diff --quiet $expected HEAD -- @Folders 2>$null
    if ($LASTEXITCODE -ne 0) {
        Write-Host "ERROR: embedding check: rdc-usb-core is at $head, whose files under $where differ from those of the recorded commit $expected"
        exit 1
    }
    Write-Host "OK: embedding check: rdc-usb-core is at $head; its files under $where are those of the recorded commit $expected"
}

$dirty = @(& git -C $CoreDir status --porcelain -- @Folders 2>$null)
if ($dirty.Count -gt 0) {
    Write-Host "WARNING: embedding check: rdc-usb-core has $($dirty.Count) changed file(s) under $where; a build of them is not one of commit $expected"
}
exit 0
