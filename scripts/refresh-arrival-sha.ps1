# refresh-arrival-sha.ps1 - recompute sha256_here and blob_id_here in every arrival
# manifest, ARRIVAL*.tsv anywhere in the tree, from the files as the working
# tree holds them.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\refresh-arrival-sha.ps1
#       [-Root <tree>] [-Manifest <path from the root> ...] [-Check]
# Run it after changing a file listed in a live manifest and commit the
# rows it changes with the change
# to the file. Only the stale destination hash cells are written; every
# other cell, the order of the columns and of the rows and the header stay as
# they are, and the file stays ASCII with CRLF endings. A manifest whose rows
# all hold is not written. The approach is rdc-usb-windows's
# scripts\refresh-arrival-sha.ps1, written again here with the manifest
# reading in the one file.
#
# Nothing is written when anything is wrong: a manifest that cannot be read
# as the scheme has it (a byte of 0x80 or above, a line ending other than
# CRLF, a header without exactly one file_here, sha256_here and blob_id_here column or
# naming a column twice, a row with another count of columns, a path that is
# not from the root of the tree, a file listed twice, a path through a
# reparse point), a missing manifest, or a row whose file is not there. A row is not dropped for
# a missing file; that is the arrival's own business, so the refresh stops
# and says which. The containment checks assume a tree that nothing changes
# while the script runs; they are not a defence against concurrent tampering.
#
# -Check writes nothing and exits 1 when any row is stale (or anything is
# wrong), naming each stale row as the refresh would print it. It reads no
# source repository. Source hashes and adaptation records are kept separately.
# The blob ID is the SHA-1 of Git's blob header and the exact working bytes.
#
# Each row changed names the stale columns and their old and new values, then one
# summary line. The cases of the self-test (nothing stale, one stale cell,
# a missing file, a manifest not in CRLF, a row of the wrong width, a file
# listed twice, a path out of the tree, the other cells and the CRLF endings
# kept) run in a scratch folder on every invocation, before the tree is read;
# if one gives the wrong answer nothing is refreshed and the exit is 1.
#
# Exit 0 when every manifest was read and written as needed, 1 otherwise.

[CmdletBinding()]
param(
    [string]$Root = "",
    # Only these manifests, by path from the root of the tree; default every
    # arrival manifest in the tree.
    [string[]]$Manifest = @(),
    [switch]$Check
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version 2.0
if ($Root -eq "") { $Root = Join-Path $PSScriptRoot ".." }
$Root = (Resolve-Path -LiteralPath $Root).Path

function Get-Sha256Hex([byte[]]$Bytes) {
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try {
        return (($sha.ComputeHash($Bytes) | ForEach-Object { $_.ToString("x2") }) -join "")
    } finally {
        $sha.Dispose()
    }
}

function Get-BlobId([byte[]]$Bytes) {
    $length = $Bytes.Length.ToString([System.Globalization.CultureInfo]::InvariantCulture)
    $header = [System.Text.Encoding]::ASCII.GetBytes("blob $length`0")
    $sha = [System.Security.Cryptography.SHA1]::Create()
    try {
        $null = $sha.TransformBlock($header, 0, $header.Length, $header, 0)
        $null = $sha.TransformFinalBlock($Bytes, 0, $Bytes.Length)
        return (($sha.Hash | ForEach-Object { $_.ToString("x2") }) -join "")
    } finally {
        $sha.Dispose()
    }
}

# Why $Rel, a path from the root of the tree with forward slashes, does not
# stay inside it through ordinary folders, or "" when it does. A part not
# there yet is not judged: a missing file is the caller's.
function Get-PathFault([string]$Tree, [string]$Rel) {
    if ($Rel -eq "" -or [System.IO.Path]::IsPathRooted($Rel) -or $Rel.Contains("\") -or $Rel.Contains(":")) {
        return "'$Rel' is not a path from the root of the tree with forward slashes"
    }
    $parts = $Rel -split "/"
    foreach ($p in $parts) {
        if ($p -eq "" -or $p -eq "." -or $p -eq ".." -or $p.EndsWith(".") -or $p.EndsWith(" ")) {
            return "'$Rel' is not a path from the root of the tree with forward slashes (an empty part, or one that is '.' or '..' or ends in a dot or a space, which Windows reads as another name)"
        }
    }
    $at = $Tree
    $seen = @()
    foreach ($p in $parts) {
        $at = Join-Path $at $p
        $seen += $p
        if (-not (Test-Path -LiteralPath $at)) { return "" }
        if (([System.IO.File]::GetAttributes($at) -band [System.IO.FileAttributes]::ReparsePoint) -ne 0) {
            return "'$Rel' passes through a reparse point (a junction or a link) at '$($seen -join '/')'; a path is read and written only through ordinary folders inside the tree"
        }
    }
    return ""
}

# Validate one manifest and prepare its new text in memory.
function Update-Manifest([string]$Tree, [string]$Rel) {
    $r = @{ Faults = @(); Rows = 0; Changes = @(); Text = "" }
    $pf = Get-PathFault $Tree $Rel
    if ($pf -ne "") { $r.Faults += "${Rel}: the manifest: $pf"; return $r }
    $path = Join-Path $Tree $Rel
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        $r.Faults += "${Rel}: the manifest is not there as a file"
        return $r
    }
    $bytes = [System.IO.File]::ReadAllBytes($path)
    foreach ($b in $bytes) {
        if ($b -ge 0x80) { $r.Faults += "${Rel}: a byte of 0x80 or above; a manifest is ASCII"; return $r }
    }
    $text = [System.Text.Encoding]::ASCII.GetString($bytes)
    if ($text -match '(?<!\r)\n' -or $text -match '\r(?!\n)') {
        $r.Faults += "${Rel}: a line ending other than CRLF; a manifest is CRLF"
        return $r
    }
    if (-not $text.EndsWith("`r`n")) { $r.Faults += "${Rel}: does not end with CRLF"; return $r }
    # The last element is the empty string after the final CRLF.
    $lines = $text -split "`r`n"
    $header = $lines[0] -split "`t"
    $names = @{}
    foreach ($h in $header) {
        if ($names.ContainsKey($h)) { $r.Faults += "${Rel}: its header names the column '$h' more than once"; return $r }
        $names[$h] = $true
    }
    $fileCol = [array]::IndexOf($header, "file_here")
    $shaCol = [array]::IndexOf($header, "sha256_here")
    $blobCol = [array]::IndexOf($header, "blob_id_here")
    if ($fileCol -lt 0 -or $shaCol -lt 0 -or $blobCol -lt 0) {
        $r.Faults += "${Rel}: its header must name file_here, sha256_here and blob_id_here"
        return $r
    }
    $listed = @{}
    $changes = @()
    $faults = @()
    $rows = 0
    for ($i = 1; $i -lt $lines.Count - 1; $i++) {
        if ($lines[$i] -eq "") { $faults += "${Rel}: line $($i + 1) is empty"; continue }
        $fields = $lines[$i] -split "`t"
        if ($fields.Count -ne $header.Count) {
            $faults += "${Rel}: line $($i + 1) has $($fields.Count) columns, the header $($header.Count)"
            continue
        }
        $file = $fields[$fileCol]
        $pf = Get-PathFault $Tree $file
        if ($pf -ne "") { $faults += "${Rel}: line $($i + 1): $pf"; continue }
        if ($listed.ContainsKey($file)) {
            $faults += "${Rel}: $file is listed twice (lines $($listed[$file] + 1) and $($i + 1))"
            continue
        }
        $listed[$file] = $i
        $rows++
        $full = Join-Path $Tree $file
        if (-not (Test-Path -LiteralPath $full -PathType Leaf)) {
            $faults += "${Rel}: lists $file, which is not there"
            continue
        }
        $data = [System.IO.File]::ReadAllBytes($full)
        $actual = @{}
        $actual[$shaCol] = Get-Sha256Hex $data
        $actual[$blobCol] = Get-BlobId $data
        $stale = @()
        foreach ($col in @($shaCol, $blobCol)) {
            if ($actual[$col] -cne $fields[$col]) {
                $stale += "$($header[$col]) $($fields[$col]) -> $($actual[$col])"
                $fields[$col] = $actual[$col]
            }
        }
        if ($stale.Count -gt 0) {
            $changes += "${Rel}: $file $($stale -join ', ')"
            $lines[$i] = $fields -join "`t"
        }
    }
    $r.Rows = $rows
    if ($faults.Count -gt 0) { $r.Faults = $faults; return $r }
    if ($changes.Count -gt 0) { $r.Changes = $changes; $r.Text = ($lines -join "`r`n") }
    return $r
}

# Reads the manifests, and writes the changed ones unless $CheckOnly or a
# fault. Returns @{ Exit; Output (lines to print) }.
function Invoke-Refresh([string]$Tree, [string[]]$Manifests, [bool]$CheckOnly) {
    $out = @()
    $faults = @()
    $changes = @()
    $writes = @()
    $rows = 0
    foreach ($man in $Manifests) {
        $u = Update-Manifest $Tree $man
        $faults += $u.Faults
        $rows += $u.Rows
        $changes += $u.Changes
        if ($u.Text -ne "") { $writes += ,@{ Rel = $man; Text = $u.Text } }
    }
    if ($faults.Count -gt 0) {
        $out += "ERROR: refresh: nothing written:"
        foreach ($f in $faults) { $out += "  $f" }
        return @{ Exit = 1; Output = $out }
    }
    if ($CheckOnly) {
        if ($changes.Count -gt 0) {
            $out += "ERROR: arrival hash check: a row does not describe the file it names:"
            foreach ($c in $changes) { $out += "  $c" }
            $out += "Run scripts\refresh-arrival-sha.ps1 and commit the rows it changes with the change to the file."
            return @{ Exit = 1; Output = $out }
        }
        $out += ("OK: arrival hash check: {0} manifest(s), {1} row(s), each SHA-256 and Git blob ID matches its file" -f $Manifests.Count, $rows)
        return @{ Exit = 0; Output = $out }
    }
    # Every new text goes to a file beside its manifest first; only when all
    # of them are written is each put in place, so a write that fails leaves
    # every manifest as it was.
    $staged = @()
    try {
        foreach ($w in $writes) {
            $dest = Join-Path $Tree $w.Rel
            $tmp = $dest + ".refresh.tmp"
            # Created new (a path already there is refused, so nothing existing
            # is truncated, followed or later removed) and registered before it
            # is written, so that a write that fails half way is still cleaned
            # up.
            $fs = [System.IO.File]::Open($tmp, [System.IO.FileMode]::CreateNew, [System.IO.FileAccess]::Write)
            $staged += ,@{ Tmp = $tmp; Dest = $dest }
            try {
                $bytes = [System.Text.Encoding]::ASCII.GetBytes($w.Text)
                $fs.Write($bytes, 0, $bytes.Length)
            } finally { $fs.Dispose() }
        }
        foreach ($s in $staged) {
            [System.IO.File]::Replace($s.Tmp, $s.Dest, [NullString]::Value)
        }
    } catch {
        # A staging file is removed only while its manifest is still there; one
        # whose manifest a failed replace left missing is the last copy and is
        # kept, and named.
        $kept = @()
        foreach ($s in $staged) {
            if (-not (Test-Path -LiteralPath $s.Tmp)) { continue }
            if (Test-Path -LiteralPath $s.Dest -PathType Leaf) {
                Remove-Item -LiteralPath $s.Tmp -Force -ErrorAction SilentlyContinue
            } else {
                $kept += $s.Tmp
            }
        }
        $msg = "ERROR: refresh: a manifest could not be written ($($_.Exception.Message)); the manifests not yet replaced are as they were"
        if ($kept.Count -gt 0) { $msg += "; kept, the only copy of its new text: " + ($kept -join ", ") }
        return @{ Exit = 1; Output = @($msg) }
    }
    foreach ($c in $changes) { $out += $c }
    $out += ("OK: refresh: {0} manifest(s), {1} row(s) read; {2} row(s) refreshed in {3} manifest(s)" -f $Manifests.Count, $rows, $changes.Count, $writes.Count)
    return @{ Exit = 0; Output = $out }
}

function Get-Manifests([string]$Tree) {
    $listed = & git -C $Tree ls-files -z --cached --others --exclude-standard
    if ($LASTEXITCODE -ne 0) { throw "git ls-files failed in $Tree (exit $LASTEXITCODE)" }
    $found = @()
    foreach ($rel in (("$listed" -split "`0") | Where-Object { $_ -ne "" })) {
        $leaf = $rel.Substring($rel.LastIndexOf("/") + 1)
        if ($leaf -like "ARRIVAL*.tsv") { $found += $rel }
    }
    $a = @($found | Sort-Object -Unique)
    [System.Array]::Sort($a, [System.StringComparer]::Ordinal)
    return ,$a
}

# ---- self-test ----------------------------------------------------------------

function Write-Ascii([string]$Path, [string]$Text) {
    $dir = Split-Path -Parent $Path
    if (-not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Force -Path $dir | Out-Null }
    [System.IO.File]::WriteAllBytes($Path, [System.Text.Encoding]::ASCII.GetBytes($Text))
}

function Read-Ascii([string]$Path) {
    return [System.Text.Encoding]::ASCII.GetString([System.IO.File]::ReadAllBytes($Path))
}

function Get-Row([string]$File, [string]$Sha, [string]$Notes) {
    $blob = if ($File -eq "d/b.c") { $testBlobB } else { $testBlobA }
    return "$File`tsrc/$File`t$Sha`t$blob`t$Notes`r`n"
}

function New-Case([string]$Scratch, [string]$Name, [string]$ManifestText) {
    $t = Join-Path $Scratch $Name
    Write-Ascii (Join-Path $t "d/a.c") "alpha`r`n"
    Write-Ascii (Join-Path $t "d/b.c") "beta`r`n"
    Write-Ascii (Join-Path $t "d/ARRIVAL-x.tsv") $ManifestText
    return $t
}

function Invoke-SelfTest {
    $scratch = Join-Path ([System.IO.Path]::GetTempPath()) ("rdcu-refresh-sha-" + [guid]::NewGuid().ToString("N"))
    New-Item -ItemType Directory -Path $scratch | Out-Null
    $bad = New-Object System.Collections.Generic.List[string]
    $n = 0
    try {
        $shaA = Get-Sha256Hex ([System.Text.Encoding]::ASCII.GetBytes("alpha`r`n"))
        $shaB = Get-Sha256Hex ([System.Text.Encoding]::ASCII.GetBytes("beta`r`n"))
        # Expected values from git hash-object --no-filters on the fixture bytes.
        $testBlobA = "56aa9523229e4f53c8c6ac38a496acee23b976bb"
        $testBlobB = "fbdf55920abab744b049a7c03dc34d8d7eb01021"
        $zero = "0" * 64
        $head = "file_here`tsource_path`tsha256_here`tblob_id_here`tnotes`r`n"
        $man = "d/ARRIVAL-x.tsv"

        # 1. Nothing stale: exit 0, nothing refreshed, the file's bytes untouched.
        $m1 = $head + (Get-Row "d/a.c" $shaA "x y") + (Get-Row "d/b.c" $shaB "none")
        $t = New-Case $scratch "nochange" $m1
        $r = Invoke-Refresh $t @($man) $false
        $n++; if ($r.Exit -ne 0) { $bad.Add("no change: exit $($r.Exit)") }
        $n++; if (($r.Output -join "`n") -notmatch "0 row\(s\) refreshed in 0 manifest") { $bad.Add("no change: summary $($r.Output -join '|')") }
        $n++; if ((Read-Ascii (Join-Path $t $man)) -cne $m1) { $bad.Add("no change: the manifest was rewritten") }
        $c = Invoke-Refresh $t @($man) $true
        $n++; if ($c.Exit -ne 0) { $bad.Add("no change, check: exit $($c.Exit)") }

        # 2. One stale cell: only that cell changes; the other cells, the order and the CRLF stay.
        $m2 = $head + (Get-Row "d/a.c" $zero "x y") + (Get-Row "d/b.c" $shaB "none")
        $want2 = $head + (Get-Row "d/a.c" $shaA "x y") + (Get-Row "d/b.c" $shaB "none")
        $t = New-Case $scratch "onestale" $m2
        $c = Invoke-Refresh $t @($man) $true
        $n++; if ($c.Exit -ne 1) { $bad.Add("one stale, check: exit $($c.Exit)") }
        $n++; if ((Read-Ascii (Join-Path $t $man)) -cne $m2) { $bad.Add("one stale, check: it wrote") }
        $r = Invoke-Refresh $t @($man) $false
        $n++; if ($r.Exit -ne 0) { $bad.Add("one stale: exit $($r.Exit)") }
        $n++; if ($r.Output[0] -cne "d/ARRIVAL-x.tsv: d/a.c sha256_here $zero -> $shaA") { $bad.Add("one stale: printed $($r.Output[0])") }
        $n++; if (($r.Output -join "`n") -notmatch "2 row\(s\) read; 1 row\(s\) refreshed in 1 manifest") { $bad.Add("one stale: summary $($r.Output -join '|')") }
        $got = Read-Ascii (Join-Path $t $man)
        $n++; if ($got -cne $want2) { $bad.Add("one stale: not the old manifest with that one cell changed") }
        $n++; if ($got -match '(?<!\r)\n' -or -not $got.EndsWith("`r`n")) { $bad.Add("CRLF kept: a line ending other than CRLF") }
        $again = Invoke-Refresh $t @($man) $false
        $n++; if (($again.Output -join "`n") -notmatch "0 row\(s\) refreshed") { $bad.Add("one stale, again: a second run still refreshed a row") }

        # A stale blob ID alone fails check and refresh restores it.
        $wrongBlob = "0" * 40
        $mBlob = $m1.Replace($testBlobA, $wrongBlob)
        $t = New-Case $scratch "stale-blob" $mBlob
        $c = Invoke-Refresh $t @($man) $true
        $n++; if ($c.Exit -ne 1 -or (Read-Ascii (Join-Path $t $man)) -cne $mBlob) { $bad.Add("stale blob, check: exit $($c.Exit) or it wrote") }
        $r = Invoke-Refresh $t @($man) $false
        $n++; if ($r.Exit -ne 0 -or $r.Output[0] -cne "${man}: d/a.c blob_id_here $wrongBlob -> $testBlobA" -or
                  (Read-Ascii (Join-Path $t $man)) -cne $m1) { $bad.Add("stale blob: exit $($r.Exit) or wrong refresh") }

        $r = Invoke-Refresh $t @("d/ARRIVAL-missing.tsv") $true
        $n++; if ($r.Exit -ne 1 -or ($r.Output -join "`n") -notmatch "d/ARRIVAL-missing\.tsv: the manifest is not there as a file") {
            $bad.Add("missing manifest: $($r.Output -join '|')")
        }

        # 3. A missing file: error naming it, nothing written, even for the stale row beside it.
        $m3 = $head + (Get-Row "d/a.c" $zero "x") + (Get-Row "d/gone.c" $shaB "y")
        $t = New-Case $scratch "missing" $m3
        $r = Invoke-Refresh $t @($man) $false
        $n++; if ($r.Exit -ne 1) { $bad.Add("missing file: exit $($r.Exit)") }
        $n++; if (($r.Output -join "`n") -notmatch "lists d/gone\.c, which is not there") { $bad.Add("missing file: not named: $($r.Output -join '|')") }
        $n++; if ((Read-Ascii (Join-Path $t $man)) -cne $m3) { $bad.Add("missing file: the manifest was written") }

        # 4. LF endings, a short row, a file listed twice, a path out of the tree: refused, not written.
        $m4 = ($head + (Get-Row "d/a.c" $zero "x")).Replace("`r`n", "`n")
        $t = New-Case $scratch "lf" $m4
        $r = Invoke-Refresh $t @($man) $false
        $n++; if ($r.Exit -ne 1 -or (Read-Ascii (Join-Path $t $man)) -cne $m4) { $bad.Add("LF manifest: exit $($r.Exit) or it wrote") }
        $m5 = $head + "d/a.c`t$zero`r`n"
        $t = New-Case $scratch "short" $m5
        $r = Invoke-Refresh $t @($man) $false
        $n++; if ($r.Exit -ne 1 -or ($r.Output -join "`n") -notmatch "has 2 columns, the header 5") { $bad.Add("short row: exit $($r.Exit)") }
        $m6 = $head + (Get-Row "d/a.c" $zero "x") + (Get-Row "d/a.c" $zero "y")
        $t = New-Case $scratch "twice" $m6
        $r = Invoke-Refresh $t @($man) $false
        $n++; if ($r.Exit -ne 1 -or ($r.Output -join "`n") -notmatch "listed twice") { $bad.Add("file twice: exit $($r.Exit)") }
        $m7 = $head + (Get-Row "../a.c" $zero "x")
        $t = New-Case $scratch "dotdot" $m7
        $r = Invoke-Refresh $t @($man) $false
        $n++; if ($r.Exit -ne 1) { $bad.Add("path out of the tree: exit $($r.Exit)") }

        # 5a. An upper-case spelling of the right hash is stale (the arrival check compares exactly); a path with a dot alias is refused.
        $m9 = $head + (Get-Row "d/a.c" $shaA.ToUpper() "x")
        $t = New-Case $scratch "upper" $m9
        $c = Invoke-Refresh $t @($man) $true
        $n++; if ($c.Exit -ne 1) { $bad.Add("upper-case hash: check exit $($c.Exit)") }
        $r = Invoke-Refresh $t @($man) $false
        $n++; if ($r.Exit -ne 0 -or (Read-Ascii (Join-Path $t $man)) -cne ($head + (Get-Row "d/a.c" $shaA "x"))) { $bad.Add("upper-case hash: exit $($r.Exit) or not lower-cased") }
        $m10 = $head + (Get-Row "d/a.c" $shaA "x") + (Get-Row "d./a.c" $shaA "y")
        $t = New-Case $scratch "alias" $m10
        $r = Invoke-Refresh $t @($man) $false
        $n++; if ($r.Exit -ne 1) { $bad.Add("dot alias of a path: exit $($r.Exit)") }
        # A staging write that fails (a folder where the staging file goes) writes nothing.
        $t = New-Case $scratch "stagefail" ($head + (Get-Row "d/a.c" $zero "x"))
        New-Item -ItemType Directory -Path (Join-Path $t ($man + ".refresh.tmp")) | Out-Null
        $r = Invoke-Refresh $t @($man) $false
        $n++; if ($r.Exit -ne 1 -or (Read-Ascii (Join-Path $t $man)) -cne ($head + (Get-Row "d/a.c" $zero "x"))) { $bad.Add("staging write fails: exit $($r.Exit) or the manifest changed") }
        # A file already at the staging path is refused, left as it was, and not removed.
        $t = New-Case $scratch "stageexists" ($head + (Get-Row "d/a.c" $zero "x"))
        Write-Ascii (Join-Path $t ($man + ".refresh.tmp")) "keep`r`n"
        $r = Invoke-Refresh $t @($man) $false
        $n++; if ($r.Exit -ne 1 -or (Read-Ascii (Join-Path $t $man)) -cne ($head + (Get-Row "d/a.c" $zero "x"))) { $bad.Add("existing staging file: exit $($r.Exit) or the manifest changed") }
        $n++; if (-not (Test-Path -LiteralPath (Join-Path $t ($man + ".refresh.tmp")) -PathType Leaf) -or (Read-Ascii (Join-Path $t ($man + ".refresh.tmp"))) -cne "keep`r`n") { $bad.Add("existing staging file: it was changed or removed") }
        # A trailing space in a path part is refused.
        $t = New-Case $scratch "space" ($head + (Get-Row "d /a.c" $zero "x"))
        $r = Invoke-Refresh $t @($man) $false
        $n++; if ($r.Exit -ne 1) { $bad.Add("trailing space in a path part: exit $($r.Exit)") }
        # A manifest that cannot be replaced (held open) leaves the ones not yet replaced as they were and no staging file behind.
        $m11 = $head + (Get-Row "d/a.c" $zero "x")
        $t = New-Case $scratch "locked" $m11
        Write-Ascii (Join-Path $t "e/ARRIVAL-y.tsv") ($head + (Get-Row "d/b.c" $zero "y"))
        $fs = [System.IO.File]::Open((Join-Path $t "e/ARRIVAL-y.tsv"), "Open", "Read", "Read")
        try { $r = Invoke-Refresh $t @("e/ARRIVAL-y.tsv", $man) $false } finally { $fs.Dispose() }
        $n++; if ($r.Exit -ne 1) { $bad.Add("locked manifest: exit $($r.Exit)") }
        $n++; if ((Read-Ascii (Join-Path $t $man)) -cne $m11) { $bad.Add("locked manifest: the other manifest was written") }
        $n++; if (@(Get-ChildItem -LiteralPath $t -Recurse -Filter "*.refresh.tmp").Count -ne 0) { $bad.Add("locked manifest: a staging file was left") }

        # 5. Another cell holding the old hash text, and an empty last cell, stay as they are.
        $m8 = $head + (Get-Row "d/a.c" $zero "keeps $zero in notes") + (Get-Row "d/b.c" $zero "")
        $want8 = $head + (Get-Row "d/a.c" $shaA "keeps $zero in notes") + (Get-Row "d/b.c" $shaB "")
        $t = New-Case $scratch "othercells" $m8
        $r = Invoke-Refresh $t @($man) $false
        $n++; if ($r.Exit -ne 0 -or (Read-Ascii (Join-Path $t $man)) -cne $want8) { $bad.Add("other cells: exit $($r.Exit) or another cell changed") }

    } finally {
        Remove-Item -LiteralPath $scratch -Recurse -Force -ErrorAction SilentlyContinue
    }
    return @{ Cases = $n; Bad = $bad }
}

$st = Invoke-SelfTest
if ($st.Bad.Count -gt 0) {
    Write-Host "ERROR: refresh self-test: nothing was refreshed; the refresh is broken:"
    foreach ($b in $st.Bad) { Write-Host "  $b" }
    exit 1
}

$all = Get-Manifests $Root
$chosen = @()
if ($Manifest.Count -eq 0) {
    $chosen = $all
} else {
    foreach ($m in $Manifest) {
        $rel = $m.Replace("\", "/")
        if ($all -notcontains $rel) {
            Write-Host "ERROR: refresh: $m is not an arrival manifest of the tree (ARRIVAL*.tsv among its files)"
            exit 1
        }
        $chosen += $rel
    }
}
$res = Invoke-Refresh $Root $chosen ([bool]$Check)
foreach ($l in $res.Output) { Write-Host $l }
Write-Host ("({0} self-test checks)" -f $st.Cases)
exit $res.Exit
