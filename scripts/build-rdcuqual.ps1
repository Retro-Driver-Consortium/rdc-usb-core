# build-rdcuqual.ps1 - RDCUQUAL's build with its own toolchain (design record
# 0028, section 5; roadmap task 7.2).
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build-rdcuqual.ps1
#       [-Watcom <dir>] [-Out <dir>] [-SelfTest | -FixtureUsb3]
#
# rdcuqual\build.cmd, as it arrived from xHCI98, writes its objects, map and
# program beside its sources. The build uses a copy to keep these outputs
# out of the source tree:
# rdcuqual\ and the routing quirk's files it reads (record 0028, section 3:
# xhci_pirq.c, xhci_pirq.h and the types header xhci_types.h of src\xhci\,
# record 0048, steps 3 and 4) are copied into <Out>, in the same places
# relative to each other, and build.cmd is run there with WATCOM set. build.cmd runs the
# batch-file guard (test\check-bat-eol.ps1, over every .BAT and .CMD below
# <Out>), the seven host suites (test\run-host-tests.cmd) and the program's
# wmake build; it stops at the first that fails.
#
# The kit is -Watcom, else the environment variable WATCOM (the one
# scripts\build-usb.ps1 reads), else build.cmd's own default C:\WATCOM.
# -Out defaults to out\rdcuqual-build under the tree (git-ignored); it is
# emptied first, so it must be a directory of its own below the tree's out\:
# a path that resolves to the tree, to out\ itself, to anything outside out\,
# or to a folder that overlaps a source or local reference directory
# is refused before anything is deleted. The check also refuses a
# path on which an existing folder below the tree is a junction or link, and
# an existing -Out that holds one anywhere inside it, since the spelled path
# is then not the path a recursive delete reaches.
# -SelfTest runs that test on its cases (the tree as given and as ., the
# arrived sources as given and as rdcuqual, out\ itself, the sources reached
# from out\ by .., the folder above the tree; and two accepted folders below
# out\), then makes junctions under out\ (mklink /J) to the tree and to
# rdcuqual\, and one inside a plain folder, sees each refused, removes them as
# links (rmdir), and builds nothing.
#
# -FixtureUsb3 prepares the staged sources for the private qmodel-c reading
# before the same host suites and DOS build (design record 0028).
#
# Exit 0 when build.cmd exits 0 and the program is made; 1 otherwise. The
# program is <Out>\rdcuqual\rdcuqual.exe (RDCUQUAL.EXE; DOS reads names
# without case), its map beside it.

[CmdletBinding()]
param(
    [string]$Watcom = "",
    [string]$Out = "",
    [switch]$SelfTest,
    [switch]$FixtureUsb3
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version 2.0
$Root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot "..")).Path
# Kits: a variable that is set wins; else the kit linked into tools\ (docs\build-and-test.md).
if (-not $env:WATCOM) { $kitDir = Join-Path $Root "tools\watcom"; if (Test-Path -LiteralPath $kitDir) { $env:WATCOM = $kitDir } }

# The full path of a directory as given, relative to the current location.
function Get-FullDir([string]$Path) {
    if (-not [System.IO.Path]::IsPathRooted($Path)) { $Path = Join-Path (Get-Location).Path $Path }
    return [System.IO.Path]::GetFullPath($Path).TrimEnd("\")
}

# Why -Out may not be emptied, or "" when it may: it must lie below
# <Root>\out\, not be out\ itself, and neither hold nor lie in a tracked
# folder. Paths are compared whole, after . and .. are resolved, without case.
function Get-OutRefusal([string]$TreeRoot, [string]$OutPath) {
    if ($OutPath -eq "") { return "no directory given" }
    $full = Get-FullDir $OutPath
    $rootFull = Get-FullDir $TreeRoot
    $outBase = $rootFull + "\out"
    $f = $full.ToLowerInvariant()
    if (-not $f.StartsWith($outBase.ToLowerInvariant() + "\")) {
        return "$full is not a directory of its own below $outBase"
    }
    foreach ($s in @("rdcuqual", "src", "scripts", "tests", "docs", "external")) {
        $sf = ($rootFull + "\" + $s).ToLowerInvariant()
        if ($f -eq $sf -or $f.StartsWith($sf + "\") -or $sf.StartsWith($f + "\")) {
            return "$full overlaps the sources ($rootFull\$s)"
        }
    }
    # The spelled path is not the path the delete reaches when a folder on it
    # is a junction or a symbolic link: every existing folder from out\ down
    # to -Out itself must be a plain folder.
    $walk = $rootFull
    foreach ($part in $full.Substring($rootFull.Length + 1).Split("\")) {
        $walk = $walk + "\" + $part
        if (-not (Test-Path -LiteralPath $walk)) { break }
        $item = Get-Item -LiteralPath $walk -Force
        if ($item.Attributes -band [System.IO.FileAttributes]::ReparsePoint) {
            return "$walk, on the way to $full, is a junction or link"
        }
    }
    return ""
}

# Why the existing folder -Out may not be emptied for what it holds, or ""
# when it may: nothing inside it may be a junction or link, which a recursive
# delete could follow. The walk lists each folder's entries and never enters
# a reparse point.
function Get-ContentRefusal([string]$Dir) {
    if (-not (Test-Path -LiteralPath $Dir)) { return "" }
    $stack = New-Object System.Collections.Stack
    $stack.Push($Dir)
    while ($stack.Count -gt 0) {
        $d = $stack.Pop()
        try { $entries = @(Get-ChildItem -LiteralPath $d -Force -ErrorAction Stop) }
        catch { return "$d, inside $Dir, cannot be listed: $($_.Exception.Message)" }
        foreach ($e in $entries) {
            if ($e.Attributes -band [System.IO.FileAttributes]::ReparsePoint) {
                return "$($e.FullName), inside $Dir, is a junction or link; remove it as a link first"
            }
            if ($e.PSIsContainer) { $stack.Push($e.FullName) }
        }
    }
    return ""
}

if ($SelfTest) {
    $fails = 0
    $cases = @(
        @{ Out = $Root; Ok = $false; Label = "the tree itself" },
        @{ Out = (Join-Path $Root "rdcuqual"); Ok = $false; Label = "the arrived sources" },
        @{ Out = (Join-Path $Root "out"); Ok = $false; Label = "out itself" },
        @{ Out = (Join-Path $Root "out\..\rdcuqual"); Ok = $false; Label = "the sources from out by .." },
        @{ Out = (Join-Path $Root "out\..\src\include"); Ok = $false; Label = "the contract headers from out by .." },
        @{ Out = (Split-Path -Parent $Root); Ok = $false; Label = "the folder above the tree" },
        @{ Out = "."; Ok = $false; Label = "-Out . from the tree" },
        @{ Out = "rdcuqual"; Ok = $false; Label = "-Out rdcuqual from the tree" },
        @{ Out = (Join-Path $Root "out\rdcuqual-build"); Ok = $true; Label = "the default" },
        @{ Out = (Join-Path $Root "OUT\other\deeper"); Ok = $true; Label = "a deeper folder below out, in another case" }
    )
    Push-Location -LiteralPath $Root
    try {
        foreach ($c in $cases) {
            $r = Get-OutRefusal $Root $c.Out
            if (($r -eq "") -ne $c.Ok) {
                $fails++
                $what = if ($r -eq "") { "accepted" } else { $r }
                Write-Host ("FAIL {0}: {1}" -f $c.Label, $what)
            }
        }
    } finally { Pop-Location }
    # Junctions under out\, made for these cases and removed as links after:
    # one to the tree and one to rdcuqual\ (each must stop the path test),
    # and one inside a plain folder (which must stop the content test).
    $scratch = Join-Path $Root ("out\rdcuqual-selftest-" + [guid]::NewGuid().ToString("N"))
    $jRoot = Join-Path $scratch "j-root"
    $jQual = Join-Path $scratch "j-qual"
    $plain = Join-Path $scratch "plain"
    $jInner = Join-Path $plain "sub\j-inner"
    New-Item -ItemType Directory -Path (Join-Path $plain "sub") -Force | Out-Null
    $made = @()
    $extra = 0
    try {
        foreach ($j in @(@($jRoot, $Root), @($jQual, (Join-Path $Root "rdcuqual")), @($jInner, $Root))) {
            & cmd.exe /d /c "mklink /J `"$($j[0])`" `"$($j[1])`"" | Out-Null
            if (-not (Test-Path -LiteralPath $j[0])) { throw "mklink /J $($j[0]) failed" }
            $made += $j[0]
        }
        $jcases = @(
            @{ Out = (Join-Path $jRoot "rdcuqual"); Label = "a junction under out to the tree, then rdcuqual" },
            @{ Out = (Join-Path $jRoot "out\x"); Label = "a junction under out to the tree, then out\x" },
            @{ Out = $jQual; Label = "a junction under out to rdcuqual" },
            @{ Out = (Join-Path $jQual "test"); Label = "below a junction under out to rdcuqual" }
        )
        foreach ($c in $jcases) {
            $r = Get-OutRefusal $Root $c.Out
            if ($r -eq "") { $fails++; Write-Host ("FAIL {0}: accepted" -f $c.Label) }
        }
        if ((Get-OutRefusal $Root $plain) -ne "") { $fails++; Write-Host "FAIL a plain folder under out: refused by the path test" }
        if ((Get-ContentRefusal $plain) -eq "") { $fails++; Write-Host "FAIL a plain folder holding a junction: accepted for emptying" }
        if ((Get-ContentRefusal (Join-Path $plain "sub\none")) -ne "") { $fails++; Write-Host "FAIL a folder that does not exist: refused" }
        $extra = $jcases.Count + 3
    } finally {
        # rmdir removes a junction itself, never what it points to.
        foreach ($m in $made) { & cmd.exe /d /c "rmdir `"$m`"" | Out-Null }
        # The scratch folder is deleted only when no junction is left in it.
        if ((Get-ContentRefusal $scratch) -eq "") {
            Remove-Item -LiteralPath $scratch -Recurse -Force
        } else {
            $fails++
            Write-Host "FAIL a junction of this self-test could not be removed; $scratch is left as it is"
        }
    }
    Write-Host ("build-rdcuqual self-test: {0} cases, {1} failures" -f ($cases.Count + $extra), $fails)
    if ($fails -gt 0) { exit 1 }
    exit 0
}

if ($Out -eq "") { $Out = Join-Path $Root "out\rdcuqual-build" }
$refusal = Get-OutRefusal $Root $Out
if ($refusal -ne "") {
    Write-Host "ERROR: -Out refused, since it is emptied first: $refusal."
    exit 1
}
$Out = Get-FullDir $Out
$refusal = Get-ContentRefusal $Out
if ($refusal -ne "") {
    Write-Host "ERROR: -Out refused, since it is emptied first: $refusal."
    exit 1
}
if ($Watcom -eq "") { $Watcom = if ($env:WATCOM) { $env:WATCOM } else { "C:\WATCOM" } }
if (-not ((Test-Path -LiteralPath (Join-Path $Watcom "binnt64\wmake.exe")) -or
          (Test-Path -LiteralPath (Join-Path $Watcom "binnt\wmake.exe")))) {
    Write-Host "ERROR: no Open Watcom at $Watcom (binnt64\wmake.exe or binnt\wmake.exe); set WATCOM or give -Watcom."
    exit 1
}
$Watcom = (Resolve-Path -LiteralPath $Watcom).Path

$src = Join-Path $Root "rdcuqual"
if (Test-Path -LiteralPath $Out) { Remove-Item -LiteralPath $Out -Recurse -Force }
$qualOut = Join-Path $Out "rdcuqual"
$xhciOut = Join-Path $Out "src\xhci"
New-Item -ItemType Directory -Path $qualOut, $xhciOut -Force | Out-Null

# The files git tracks or would add (as the text check reads them): a stray
# object or log in rdcuqual\, which .gitignore excludes, is not copied.
$tracked = @(& git -C $Root ls-files --cached --others --exclude-standard -- rdcuqual)
if ($LASTEXITCODE -ne 0 -or $tracked.Count -eq 0) {
    Write-Host "ERROR: git ls-files found no file of rdcuqual\ in $Root."
    exit 1
}
foreach ($rel in $tracked) {
    $from = Join-Path $Root ($rel -replace "/", "\")
    $to = Join-Path $Out ($rel -replace "/", "\")
    $dir = Split-Path -Parent $to
    if (-not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
    Copy-Item -LiteralPath $from -Destination $to
}
foreach ($f in @("xhci_pirq.c", "xhci_pirq.h", "xhci_types.h")) {
    Copy-Item -LiteralPath (Join-Path (Join-Path $Root "src\xhci") $f) -Destination (Join-Path $xhciOut $f)
}
# The base types header those include (record 0031), where their include
# path finds it: src\include beside the copy, as in the tree.
$incOut = Join-Path $Out "src\include"
New-Item -ItemType Directory -Path $incOut -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $Root "src\include\rdcutypes.h") -Destination (Join-Path $incOut "rdcutypes.h")
Write-Host ("copied {0} files of rdcuqual\, the routing quirk's 3 and src\include\rdcutypes.h into {1}" -f $tracked.Count, $Out)

if ($FixtureUsb3) {
    $fixture = Join-Path $Root "tests\fixtures\rdcuqual-usb3.py"
    & python $fixture $qualOut
    if ($LASTEXITCODE -ne 0) { exit 1 }
}

# The staged host runner checks its PE manifest before launching each image.
$hostScripts = Join-Path $Out "scripts"
New-Item -ItemType Directory -Path $hostScripts -Force | Out-Null
foreach ($f in @("host-test.rc", "host-test.manifest", "check_host_manifest.py", "run-host-image.cmd")) {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot $f) -Destination $hostScripts
}

# build.cmd reads WATCOM; set it for the child alone.
$cmd = "set `"WATCOM=$Watcom`"&& call `"$qualOut\build.cmd`""
& cmd.exe /d /c $cmd
$rc = $LASTEXITCODE
$exe = Join-Path $qualOut "rdcuqual.exe"
if ($rc -ne 0) {
    Write-Host "ERROR: rdcuqual\build.cmd failed (exit $rc)."
    exit 1
}
if (-not (Test-Path -LiteralPath $exe)) {
    Write-Host "ERROR: rdcuqual\build.cmd exited 0 but made no program in $qualOut."
    exit 1
}
$len = (Get-Item -LiteralPath $exe).Length
Write-Host ("OK: {0}, {1:N0} bytes" -f $exe, $len)
exit 0
