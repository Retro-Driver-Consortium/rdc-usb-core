# test-checks.ps1 - the build's own self-test (roadmap tasks 0.2 and 0.5;
# Phase 0's exit): a byte of 0x80 or above planted in a tracked file, an
# operating-system header planted under src\, a hard-coded tool version,
# a file with no build step, a failing host test and a stale arrival row each stop
# scripts\build.ps1 at its own step, with a non-zero exit, before the next
# step runs; and the text and rule checks pass the tree as it stands.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tests\test-checks.ps1
#       [-WorkDir <dir>] [-Keep]
#
# Each build-stop case uses a scratch Git tree containing the scripts, src,
# tests, hostlib, version sources and the list and text check inputs.
# The files are added to its index, and the fault is planted in
# it. The case runs that tree's scripts\build.ps1 with -SkipSelfTests (so
# that it does not run this script again), and reads its exit code and
# which steps it began ("== <step>"). The failing host test is planted in
# the scratch copy of tests\host\test_format.c only: its main is renamed and
# a main that calls it and returns 1 is added, so the program runs its
# cases and then fails. The host-test case needs the kits scripts\test-usb.ps1
# reads (RDCU_MSVC6, WATCOM).
#
# The trees go in a folder of this run's own under -WorkDir (default
# %TEMP%), removed at the end unless -Keep. Nothing in this tree is written.
#
# Exit 0 when every case behaved as expected; 1 otherwise.

[CmdletBinding()]
param(
    [string]$WorkDir = "",
    [switch]$Keep
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version 2.0
$repo = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot "..")).Path
. (Join-Path $repo "scripts\powershell-quote.ps1")
if ($WorkDir -eq "") { $WorkDir = [System.IO.Path]::GetTempPath() }
$WorkDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($WorkDir)
$runDir = Join-Path $WorkDir ("rdcu-build-checks-" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $runDir | Out-Null
$powershell = (Get-Process -Id $PID).Path

# The files a scratch tree holds: tracked or not yet added, not ignored.
$ErrorActionPreference = "Continue"
$listed = & git -C $repo ls-files -z --cached --others --exclude-standard -- scripts src tests hostlib rdcuqual/rdcu_version.h rdcuqual/qual.h rdcuqual/main.c .gitignore .gitattributes AGENTS.md docs/roadmap.md docs/roadmap-release-2.md
$rc = $LASTEXITCODE
$ErrorActionPreference = "Stop"
if ($rc -ne 0) { Write-Host "ERROR: git ls-files failed in $repo"; exit 1 }
$files = @(("$listed" -split "`0") | Where-Object { $_ -ne "" -and (Test-Path -LiteralPath (Join-Path $repo $_) -PathType Leaf) })

$script:n = 0
$script:failed = 0
$script:cases = 0
$script:links = @()

function New-Tree([string]$Name) {
    $script:n++
    $t = Join-Path $runDir ("{0:D2}-{1}" -f $script:n, $Name)
    foreach ($rel in $files) {
        $to = Join-Path $t $rel
        $dir = Split-Path -Parent $to
        if (-not (Test-Path -LiteralPath $dir)) { New-Item -ItemType Directory -Force -Path $dir | Out-Null }
        Copy-Item -LiteralPath (Join-Path $repo $rel) -Destination $to
    }
    # The kits linked into tools\ of this tree are linked into the scratch tree's, so that a
    # case that needs a kit finds it where the variables are not set; each link is removed,
    # not followed, at the end.
    if (Test-Path -LiteralPath (Join-Path $repo "tools") -PathType Container) {
        & cmd /c mklink /J ('"' + (Join-Path $t "tools") + '"') ('"' + (Join-Path $repo "tools") + '"') | Out-Null
        $script:links += @(Join-Path $t "tools")
    }
    $ErrorActionPreference = "Continue"
    & git -C $t init -q 2>&1 | Out-Null
    & git -C $t -c core.autocrlf=false add -A 2>&1 | Out-Null
    $ErrorActionPreference = "Stop"
    return $t
}

function Edit-Bytes([string]$Path, [scriptblock]$Change) {
    $text = [System.Text.Encoding]::ASCII.GetString([System.IO.File]::ReadAllBytes($Path))
    $new = & $Change $text
    if ($new -eq $text) { throw "the planted change did not apply to $Path" }
    [System.IO.File]::WriteAllBytes($Path, [System.Text.Encoding]::ASCII.GetBytes($new))
}

function Invoke-Tree([string]$Tree, [string]$Script, [string[]]$Arguments) {
    $ErrorActionPreference = "Continue"
    $out = & $powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $Tree $Script) @Arguments 2>&1
    $code = $LASTEXITCODE
    return @{ Code = $code; Text = (@($out | ForEach-Object { "$_" }) -join "`n") }
}

function Report([string]$What, [bool]$Ok, [string]$Detail) {
    $script:cases++
    if ($Ok) {
        Write-Host "ok: $What"
    } else {
        Write-Host "FAILED: $What"
        Write-Host ($Detail -split "`n" | Select-Object -Last 25 | ForEach-Object { "    $_" } | Out-String)
        $script:failed++
    }
}

function Test-Stop([string]$What, [string]$Tree, [string]$StopAt, [string]$NextStep, [string]$ExpectedDetail = "") {
    # The build stops at the step titled $StopAt, non-zero, and never
    # begins the step titled $NextStep.
    $r = Invoke-Tree $Tree "scripts\build.ps1" @("-SkipSelfTests")
    $began = $r.Text.Contains("== $StopAt")
    $stopped = $r.Text.Contains("ERROR: $StopAt failed")
    $went = $r.Text.Contains("== $NextStep")
    $named = $ExpectedDetail -eq "" -or $r.Text.Contains($ExpectedDetail)
    Report $What ($r.Code -ne 0 -and $began -and $stopped -and -not $went -and $named) ("exit {0}; began '{1}': {2}; stopped there: {3}; began '{4}': {5}`n{6}" -f $r.Code, $StopAt, $began, $stopped, $NextStep, $went, $r.Text)
}

try {
    # The tree as it stands passes the text and rule checks.
    $t = New-Tree "clean"
    $r = Invoke-Tree $t "scripts\check-text.ps1" @("-Root", $t)
    Report "the text check passes the tree as it stands" ($r.Code -eq 0) $r.Text
    $ErrorActionPreference = "Continue"
    $o = & python -B (Join-Path $t "scripts\check-rules.py") --root $t 2>&1
    $code = $LASTEXITCODE
    $ErrorActionPreference = "Stop"
    Report "the rule check passes the tree as it stands" ($code -eq 0) (@($o) -join "`n")

    # A byte of 0x80 in a comment of a tracked file under src\.
    $t = New-Tree "byte-0x80"
    Edit-Bytes (Join-Path $t "src\common\usbutil.c") { param($s) $s -replace "^", "/* x */`r`n" }
    $p = Join-Path $t "src\common\usbutil.c"
    $b = [System.IO.File]::ReadAllBytes($p); $b[3] = 0x80; [System.IO.File]::WriteAllBytes($p, $b)
    Test-Stop "a byte of 0x80 planted in src\common\usbutil.c stops the build at the text check" $t "text check" "rule check"

    # An operating-system header under src\.
    $t = New-Tree "os-header"
    Edit-Bytes (Join-Path $t "src\common\usbhub.c") { param($s) "#include <ntddk.h>`r`n" + $s }
    Test-Stop "#include <ntddk.h> planted in src\common\usbhub.c stops the build at the rule check" $t "rule check" "the folders' builds"

    # An operating-system call under src\.
    $t = New-Tree "os-call"
    Edit-Bytes (Join-Path $t "src\common\usbutil.c") { param($s) $s + "void RdcuPlanted(void) { KeStallExecutionProcessor(1); }`r`n" }
    Test-Stop "a call of KeStallExecutionProcessor planted in src\common\usbutil.c stops the build at the rule check" $t "rule check" "the folders' builds"

    # A controller reaching into another.
    $t = New-Tree "controller-reach"
    Edit-Bytes (Join-Path $t "src\ehci\hcehci.c") { param($s) $s + "#include `"../ohci/hcohci.c`"`r`n" }
    Test-Stop "an include of src\ohci\hcohci.c planted in src\ehci\hcehci.c stops the build at the rule check" $t "rule check" "the folders' builds"

    # A tool version that overrides the package version.
    $t = New-Tree "version-override"
    Edit-Bytes (Join-Path $t "rdcuqual\qual.h") { param($s) $s.Replace('TOOL_VERSION XHCI_VER_STR', 'TOOL_VERSION "9.8.7.6"') }
    Test-Stop "a hard-coded tool version stops the build at the version check" $t "version check" "kit fallback check"

    # A file in a folder that has no build step.
    $t = New-Tree "unbuilt-folder"
    [System.IO.File]::WriteAllBytes((Join-Path $t "src\usb4\tbt.c"), [System.Text.Encoding]::ASCII.GetBytes("int TbtPlanted;`r`n"))
    Test-Stop "a source file planted in src\usb4, which has no build step, stops the build at the folders' builds" $t "the folders' builds" "host tests (scripts\test-usb.ps1)"

    # A header of the same name as one a compile check includes, in a folder
    # no unit builds (below src\xhci, whose own files are units since design
    # record 0048, step 4): the compile check reaches src\include's, not this
    # one.
    $t = New-Tree "same-name-header"
    New-Item -ItemType Directory -Force -Path (Join-Path $t "src\xhci\sub") | Out-Null
    Copy-Item -LiteralPath (Join-Path $t "src\include\rdcutypes.h") -Destination (Join-Path $t "src\xhci\sub\rdcutypes.h")
    Test-Stop "a copy of rdcutypes.h planted in src\xhci\sub, which tests\compile\types_alone.c does not reach, stops the build at the folders' builds" $t "the folders' builds" "host tests (scripts\test-usb.ps1)"

    # A host test that fails on purpose.
    $t = New-Tree "failing-host-test"
    Edit-Bytes (Join-Path $t "tests\host\test_format.c") { param($s)
        $s -replace "(?m)^int main\(void\)", "static int RdcuPlantedMain(void)" }
    Edit-Bytes (Join-Path $t "tests\host\test_format.c") { param($s)
        $s + "/* Planted by tests\test-checks.ps1: the cases run, then the program fails. */`r`nint main(void)`r`n{`r`n    (void)RdcuPlantedMain();`r`n    return 1;`r`n}`r`n" }
    Test-Stop "a host test that fails on purpose (tests\host\test_format.c) stops the build at the host tests" $t "host tests (scripts\test-usb.ps1)" "per-unit compiles"

    # Keep the scripts' build lists visible to build.ps1 while skipping
    # compiler stages unrelated to the arrival check in this scratch tree.
    $t = New-Tree "stale-arrival"
    foreach ($script in @("scripts\test-usb.ps1", "scripts\build-usb.ps1",
                          "tests\compile\build-contract.ps1", "scripts\check-idlen.ps1",
                          "scripts\build-rdcuqual.ps1", "scripts\build-vxdh.ps1")) {
        Edit-Bytes (Join-Path $t $script) { param($s)
            $s.Replace('Set-StrictMode -Version 2.0', "Set-StrictMode -Version 2.0`r`nexit 0")
        }
    }
    $manifest = "scripts/ARRIVAL-fixture.tsv"
    $header = "file_here`tsha256_here`tblob_id_here`r`n"
    $row = ".gitignore`t" + ("0" * 64) + "`t" + ("0" * 40) + "`r`n"
    [System.IO.File]::WriteAllText((Join-Path $t $manifest), ($header + $row), [System.Text.Encoding]::ASCII)
    Test-Stop "a stale arrival row stops the build at the arrival hash check" $t `
        "arrival hash check: working-file SHA-256 and Git blob IDs" "the VxD waits' test images" `
        "${manifest}: .gitignore sha256_here"

    # The lists check (scripts\check-lists.ps1): the sentence of ticked tasks and the status lint.
    # The roadmap holds no such sentence, so each case plants one.
    $t = New-Tree "lists-stale"
    Edit-Bytes (Join-Path $t "AGENTS.md") { param($s) $s + "Tasks 0.1 and 0.2 are ticked.`r`n" }
    Test-Stop "a sentence of ticked tasks left stale in AGENTS.md stops the build at the lists check" $t "lists check" "the folders' builds"
    $r = Invoke-Tree $t "scripts\check-lists.ps1" @("-Root", $t)
    Report "the check names the sentence it should be" (($r.Code -eq 1) -and $r.Text.Contains("AGENTS.md:") -and $r.Text.Contains("stale") -and ($r.Text -match "should read .Tasks 0\.1, ")) $r.Text
    $r = Invoke-Tree $t "scripts\check-lists.ps1" @("-Root", $t, "-Fix")
    Report "-Fix rewrites it" (($r.Code -eq 0) -and $r.Text.Contains("fixed AGENTS.md")) $r.Text
    $r = Invoke-Tree $t "scripts\check-lists.ps1" @("-Root", $t)
    $bytes = [System.IO.File]::ReadAllBytes((Join-Path $t "AGENTS.md"))
    $lone = [regex]::IsMatch([System.Text.Encoding]::ASCII.GetString($bytes), "(?<![`r])`n")
    Report "and the sentence is then right, every line end still CRLF" (($r.Code -eq 0) -and -not $lone) $r.Text

    $t = New-Tree "lists-begun"
    Edit-Bytes (Join-Path $t "AGENTS.md") { param($s) $s + "Tasks 0.1 to 0.3 are begun.`r`n" }
    $r = Invoke-Tree $t "scripts\check-lists.ps1" @("-Root", $t)
    Report "a begun list naming a ticked task fails the lists check" (($r.Code -eq 1) -and $r.Text.Contains("a begun list names ticked tasks 0.1")) $r.Text

    $t = New-Tree "lists-numbers"
    Edit-Bytes (Join-Path $t "docs\roadmap-release-2.md") { param($s) $s + "- [ ] 0.1 Planted twice.`r`n" }
    $r = Invoke-Tree $t "scripts\check-lists.ps1" @("-Root", $t)
    Report "a task number held by both roadmap files fails the lists check, naming both places" (($r.Code -eq 1) -and $r.Text.Contains("docs/roadmap-release-2.md:") -and $r.Text.Contains("task 0.1 is also at docs/roadmap.md:")) $r.Text

    $t = New-Tree "lists-numbers-missing"
    Edit-Bytes (Join-Path $t "docs\roadmap.md") { param($s) $s.Replace("- [x] 0.2 ", "- [x] 0.2x ") }
    $r = Invoke-Tree $t "scripts\check-lists.ps1" @("-Root", $t)
    Report "a task number held by neither roadmap file fails the lists check" (($r.Code -eq 1) -and $r.Text.Contains("task 0.2 is in neither roadmap file")) $r.Text

    $t = New-Tree "lists-lint"
    Edit-Bytes (Join-Path $t "docs\roadmap.md") { param($s) $s.Replace("`r`n`r`n## Superseded`r`n", "`r`n99. **Planted.** Answered: yes.`r`n   - Adopted for the work, open to the maintainers: (a).`r`n`r`n## Superseded`r`n") }
    $r = Invoke-Tree $t "scripts\check-lists.ps1" @("-Root", $t, "-Lint")
    Report "the lint warns of a phrase in a decided entry and exits 0" (($r.Code -eq 0) -and $r.Text.Contains("WARNING: docs/roadmap.md:") -and $r.Text.Contains("question 99")) $r.Text
    $r = Invoke-Tree $t "scripts\check-lists.ps1" @("-Root", $t, "-Lint", "-Strict")
    Report "with -Strict the same finding fails" ($r.Code -eq 1) $r.Text

    $r = Invoke-Tree $repo "scripts\test-usb.ps1" @("-Suite", "test_heap_mutations",
        "-Out", (Join-Path $runDir "heap-mutations"))
    Report "split-pool allocator rejects altered copies" ($r.Code -eq 0) $r.Text

    # Run the stand-in cases and the relative-output cases for each available kit.
    # Match the runner's precedence, including its tools directory fallback.
    # The caller's values, put back after the cases.
    $savedCacheEnv = @{}
    foreach ($name in @("RDCU_MSVC6", "WATCOM", "RDCU_NASM", "RDCU_REBUILD")) {
        $savedCacheEnv[$name] = [Environment]::GetEnvironmentVariable($name)
    }
    if (-not $env:RDCU_MSVC6) { foreach ($kitName in @("MSVC600", "msvc6")) { $kitDir = Join-Path $repo "tools\$kitName"; if (Test-Path -LiteralPath (Join-Path $kitDir "VC98\BIN\CL.EXE") -PathType Leaf) { $env:RDCU_MSVC6 = $kitDir; break } } }
    if (-not $env:WATCOM) { $kitDir = Join-Path $repo "tools\watcom"; if (Test-Path -LiteralPath $kitDir) { $env:WATCOM = $kitDir } }
    if (-not $env:RDCU_NASM) { $kitDir = Join-Path $repo "tools\nasm\nasm.exe"; if (Test-Path -LiteralPath $kitDir) { $env:RDCU_NASM = $kitDir } }
    $cacheTools = @{
        RDCU_MSVC6 = $env:RDCU_MSVC6
        WATCOM = $env:WATCOM
        RDCU_NASM = $env:RDCU_NASM
    }
    # Back at once: the child is given them inside its own try, and nothing
    # that can fail between here and there may leave them set.
    foreach ($name in @($cacheTools.Keys)) {
        [Environment]::SetEnvironmentVariable($name, $savedCacheEnv[$name])
    }
    if (-not $cacheTools.WATCOM) { $cacheTools.WATCOM = Join-Path $repo "tools\watcom" }
    if (-not $cacheTools.RDCU_NASM) { $cacheTools.RDCU_NASM = Join-Path $repo "tools\nasm\nasm.exe" }

    $cacheCompilers = @()
    if (-not (Test-Path -LiteralPath $cacheTools.RDCU_NASM -PathType Leaf) -or
        -not (Get-Command python -CommandType Application -ErrorAction SilentlyContinue)) {
        Write-Host "skip: cache runner cases require NASM and Python"
    } else {
        if ($cacheTools.RDCU_MSVC6 -and
            (Test-Path -LiteralPath "$($cacheTools.RDCU_MSVC6)\VC98\BIN\CL.EXE" -PathType Leaf) -and
            (Test-Path -LiteralPath "$($cacheTools.RDCU_MSVC6)\VC98\BIN\LINK.EXE" -PathType Leaf)) {
            $cacheCompilers += "msvc6"
        } else {
            Write-Host "skip: msvc6 cache runner cases require a kit with CL.EXE and LINK.EXE"
        }
        $bin = "$($cacheTools.WATCOM)\binnt64"
        if (-not (Test-Path -LiteralPath "$bin\wcl386.exe" -PathType Leaf)) {
            $bin = "$($cacheTools.WATCOM)\binnt"
        }
        if ((Test-Path -LiteralPath "$bin\wcl386.exe" -PathType Leaf) -and
            (Test-Path -LiteralPath "$bin\wcc386.exe" -PathType Leaf) -and
            (Test-Path -LiteralPath "$bin\wlink.exe" -PathType Leaf)) {
            $cacheCompilers += "ow"
        } else {
            Write-Host "skip: ow cache runner cases require a kit with wcl386.exe, wcc386.exe and wlink.exe"
        }
    }

    # The child commands quote script paths as well as their arguments.
    $cacheTree = Join-Path $runDir ("tree" + [char]0x2019)
    $cacheScripts = Join-Path $cacheTree "scripts"
    New-Item -ItemType Directory -Path $cacheScripts -Force | Out-Null
    $scriptNames = @("test-testcache.ps1", "testcache.ps1", "powershell-quote.ps1", "host-test-manifest.ps1")
    if ($cacheCompilers.Count -gt 0) {
        $scriptNames += @("test-usb.ps1", "vxdh-services.py", "check_host_manifest.py", "host-test.rc", "host-test.manifest")
        foreach ($dir in @("src", "hostlib", "tests")) {
            Copy-Item -LiteralPath (Join-Path $repo $dir) -Destination $cacheTree -Recurse
        }
    }
    foreach ($name in $scriptNames) {
        Copy-Item -LiteralPath (Join-Path $repo "scripts\$name") -Destination $cacheScripts
    }
    $cacheTest = Join-Path $cacheScripts "test-testcache.ps1"
    $cacheWorkDir = Join-Path $runDir ("cache's" + [char]0x2019)
    New-Item -ItemType Directory -Path $cacheWorkDir | Out-Null
    $cacheCommand = "& '$(ConvertTo-SingleQuotedContent $cacheTest)' -WorkDir '$(ConvertTo-SingleQuotedContent $cacheWorkDir)'"
    if ($cacheCompilers.Count -gt 0) { $cacheCommand += " -Compiler " + ($cacheCompilers -join ",") }
    $cacheCommand += "`n" + 'exit $LASTEXITCODE'
    $cacheTools.RDCU_REBUILD = "1"
    try {
        foreach ($name in $cacheTools.Keys) {
            [Environment]::SetEnvironmentVariable($name, $cacheTools[$name])
        }
        $ErrorActionPreference = "Continue"
        $out = & $powershell -NoProfile -ExecutionPolicy Bypass -Command $cacheCommand 2>&1
        $r = @{ Code = $LASTEXITCODE; Text = (@($out | ForEach-Object { "$_" }) -join "`n") }
    } finally {
        $ErrorActionPreference = "Stop"
        foreach ($name in $savedCacheEnv.Keys) {
            [Environment]::SetEnvironmentVariable($name, $savedCacheEnv[$name])
        }
    }
    foreach ($compiler in $cacheCompilers) {
        Report "$compiler ran the relative-output runner cases" (
            $r.Text.Contains("ok: $compiler runner builds the VxD suite at the relative PowerShell output path") -and
            $r.Text.Contains("ok: $compiler runner reuses the VxD image on an unchanged run") -and
            $r.Text.Contains("ok: $compiler SMBIOS suites retain separate objects built with different defines")) $r.Text
    }
    Report "cache cases pass from a script path containing U+2019 with RDCU_REBUILD=1 inherited" `
        (($r.Code -eq 0) -and ($r.Text -match "test-testcache: \d+ cases, 0 failed")) $r.Text
} finally {
    foreach ($l in $script:links) { if (Test-Path -LiteralPath $l) { & cmd /c rmdir ('"' + $l + '"') | Out-Null } }
    if ($Keep) { Write-Host "scratch trees kept in $runDir" } else { Remove-Item -LiteralPath $runDir -Recurse -Force -ErrorAction SilentlyContinue }
}

Write-Host ("test-checks: {0} cases, {1} failed" -f $script:cases, $script:failed)
if ($script:failed -gt 0) { exit 1 }
exit 0
