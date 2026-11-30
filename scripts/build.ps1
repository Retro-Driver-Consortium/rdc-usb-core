# build.ps1 - the build (roadmap task 0.2): the checks' self-tests, then
# every check, the host tests and the compiles, stopping at the first
# failure with a non-zero exit.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1
#       [-SkipSelfTests]
#
# In order, each step a script of its own run in a process of its own, its
# exit code the verdict:
#   1. the self-tests of the checks: the version check's (scripts\check-version.py
#      --self-test), the rule check's (scripts\check-rules.py
#      --self-test), the embedding check's (scripts\check-embed.ps1
#      -SelfTest), the shared text comparison helpers' self-tests, the
#      sizes script's (scripts\sizes.py --self-test), the object comparison's
#      (scripts\objcompare.py --self-test; the comparison itself needs two
#      trees and is run by hand, design record 0056), the services list's
#      (scripts\vxdh-services.py --self-test), the refusals of
#      scripts\build-rdcuqual.ps1's output folder (-SelfTest), and
#      tests\test-checks.ps1, which plants a fault in a scratch copy of the
#      tree for each check and for the host tests and sees this build stop
#      at that step. -SkipSelfTests leaves them out; it exists for
#      tests\test-checks.ps1, which runs this script on its scratch trees,
#      and a build run with it says so at its start and in its last line
#   2. the text check (scripts\check-text.ps1, roadmap task 0.3), whose
#      detector's own cases run first on every run
#   3. the rule check (scripts\check-rules.py, task 0.4), and the lists check
#      (scripts\check-lists.ps1): a sentence of ticked tasks in docs\roadmap.md
#      or AGENTS.md names the tasks the two roadmap files tick (every task number in one of them), and the status lint,
#      which only warns. The version check (scripts\check-version.py) runs
#      before the kit check.
#   4. the folders' builds: every file under src\ is one a step below builds
#      (a .c file a unit of scripts\build-usb.ps1, a .h file in src\include
#      or beside such a unit, or included by a compile check of
#      tests\compile that is such a unit, a README.md, src\ARRIVAL-xhci98.tsv, the manifest of
#      the xHCI files moved into src\xhci, design record 0048, section 5);
#      any other file, as the first file of a core not yet given its build
#      step, stops the build here (task 0.2)
#   5. the host tests (scripts\test-usb.ps1, task 0.5), MSVC 6.0 and Open
#      Watcom 2, every test built again (RDCU_REBUILD=1 for every step)
#   6. the per-unit compiles and the link of everything under src\ on the
#      four toolchains (scripts\build-usb.ps1, task 6.2)
#   7. the contract's compile-only checks (tests\compile\build-contract.ps1)
#   8. the identifier lengths each compiler keeps, held against the sources
#      (scripts\check-idlen.ps1, task 6.4)
#   9. RDCUQUAL's build with its own toolchain (scripts\build-rdcuqual.ps1,
#      design record 0028, task 7.2): rdcuqual\build.cmd, run in a copy
#      under out\, with its batch-file guard and its seven host suites
#   9a. the VxD helpers' compile check (scripts\build-vxdh.ps1, design record
#      0035, section 6): every file of hostlib\ built by a step, each C file
#      compiled alone with the VxD options, each assembly file assembled,
#      both with and without RDCV_WIN3
#  10. the arrival hash check: every manifest's working-file SHA-256 and Git
#      blob ID checked by scripts\refresh-arrival-sha.ps1 -Check.
#  11. the test images of the VxD waits' readings (scripts\build-vxdwait.ps1,
#      design record 0035, section 13): out\vxdwait\RDCVWT.386, RDCVWS.386
#      and RDCVWN.386, using the local scripts\fixvxd.py.
#
# The text and rule checks and the folders' step read source alone, so they
# come before any toolchain. The kits are named by the environment
# variables the build steps read, else found in tools\ (docs\build-and-test.md,
# "Toolchains"; scripts\check-kits.ps1 holds every script to that); a kit not found fails
# its step.
#
# Exit 0 when every step passed; otherwise the failed step's exit code, 1
# or above.

[CmdletBinding()]
param(
    [switch]$SkipSelfTests
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version 2.0
$Root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot "..")).Path
$powershell = (Get-Process -Id $PID).Path
$python = (Get-Command python -ErrorAction SilentlyContinue)
if ($null -eq $python) { Write-Host "ERROR: python (Python 3) is not on PATH; the build stops here."; exit 1 }
$python = $python.Source
# The build is the final check: every host test is built again, never reused
# (scripts\testcache.ps1; docs\build-and-test.md, "Reuse of test programs").
$env:RDCU_REBUILD = "1"

function Write-Step([string]$Title) {
    Write-Host ""
    Write-Host "== $Title"
}

function Stop-Build([string]$Title, [int]$Code) {
    if ($Code -lt 1) { $Code = 1 }
    Write-Host "ERROR: $Title failed (exit $Code). The build stops here."
    exit $Code
}

function Invoke-Ps([string]$Title, [string]$Script, [string[]]$Arguments = @()) {
    Write-Step $Title
    & $powershell -NoProfile -ExecutionPolicy Bypass -File $Script @Arguments
    if ($LASTEXITCODE -ne 0) { Stop-Build $Title $LASTEXITCODE }
}

function Invoke-Py([string]$Title, [string[]]$Arguments) {
    Write-Step $Title
    # -B: no byte code written beside the scripts.
    & $python -B @Arguments
    if ($LASTEXITCODE -ne 0) { Stop-Build $Title $LASTEXITCODE }
}

$arrival = Join-Path $Root "scripts\arrival"

if ($SkipSelfTests) {
    Write-Host "WARNING: -SkipSelfTests: the checks' self-tests are not run, so this build does not show that its checks catch what they exist to catch."
} else {
    Invoke-Py "self-test: version check" @((Join-Path $Root "scripts\check-version.py"), "--self-test")
    Invoke-Py "self-test: rule check" @((Join-Path $Root "scripts\check-rules.py"), "--self-test")
    Invoke-Ps "self-test: embedding check" (Join-Path $Root "scripts\check-embed.ps1") @("-SelfTest")
    foreach ($s in @("$arrival\strip_compare.py", "$arrival\apply_renames.py", "$arrival\find_citations.py")) {
        Invoke-Py ("self-test: " + [IO.Path]::GetFileName($s)) @($s, "--self-test")
    }
    Invoke-Py "self-test: sizes.py" @((Join-Path $Root "scripts\sizes.py"), "--self-test")
    Invoke-Py "self-test: objcompare.py" @((Join-Path $Root "scripts\objcompare.py"), "--self-test")
    Invoke-Py "self-test: vxdh-services.py" @((Join-Path $Root "scripts\vxdh-services.py"), "--self-test")
    Invoke-Ps "self-test: kit fallback check" (Join-Path $Root "scripts\check-kits.ps1") @("-SelfTest")
    Invoke-Ps "self-test: build-rdcuqual.ps1 refuses an output folder it must not empty" (Join-Path $Root "scripts\build-rdcuqual.ps1") @("-SelfTest")
    Invoke-Ps "self-test: each check and the host tests stop the build (tests\test-checks.ps1)" (Join-Path $Root "tests\test-checks.ps1")
}

Invoke-Ps "text check" (Join-Path $Root "scripts\check-text.ps1") @("-Root", $Root)
Invoke-Py "rule check" @((Join-Path $Root "scripts\check-rules.py"), "--root", $Root)
Invoke-Ps "lists check" (Join-Path $Root "scripts\check-lists.ps1") @("-Root", $Root)
Invoke-Py "version check" @((Join-Path $Root "scripts\check-version.py"))
Invoke-Ps "kit fallback check" (Join-Path $Root "scripts\check-kits.ps1")
Invoke-Ps "lists lint (warnings only)" (Join-Path $Root "scripts\check-lists.ps1") @("-Root", $Root, "-Lint")

# ---- the folders' builds ----------------------------------------------------
Write-Step "the folders' builds: every file under src\ built by a step"
$unitsText = [System.IO.File]::ReadAllText((Join-Path $Root "scripts\build-usb.ps1"))
$unbuilt = @()
# The headers the compile checks of tests\compile include, those checks
# being units of build-usb.ps1: such a header is built through them
# (design record 0051, step 1: src\usb4\cm_rirqw.h, before any C file of
# src\usb4 is there). Each include is resolved as the compiler finds it:
# the unit's own folder, then the folders build-usb.ps1 names with
# Join-Path $Root as $Inc... in the order it assigns them, which is the
# order of its -I options; the first file found is the one recorded, by
# its full path, so a header of the same name elsewhere under src\ is not
# taken for it.
$incDirs = @([regex]::Matches($unitsText, '(?m)^\$Inc\w*\s*=\s*Join-Path\s+\$Root\s+"([^"]+)"') |
    ForEach-Object { Join-Path $Root $_.Groups[1].Value })
$checkedHeaders = @{}
foreach ($m in [regex]::Matches($unitsText, '"(tests\\compile\\[^"]+\.c)"')) {
    $u = Join-Path $Root $m.Groups[1].Value
    if (-not (Test-Path -LiteralPath $u -PathType Leaf)) { continue }
    $dirs = @((Split-Path -Parent $u)) + $incDirs
    foreach ($i in [regex]::Matches([System.IO.File]::ReadAllText($u), '#\s*include\s+"([^"]+)"')) {
        foreach ($d in $dirs) {
            $h = Join-Path $d $i.Groups[1].Value
            if (Test-Path -LiteralPath $h -PathType Leaf) {
                $checkedHeaders[([System.IO.Path]::GetFullPath($h)).ToLowerInvariant()] = $true
                break
            }
        }
    }
}
# A C file a host suite of test-usb.ps1 includes whole is built by that
# suite, as the xHCI adapter's file is until its link step (record 0061).
$testText = [System.IO.File]::ReadAllText((Join-Path $Root "scripts\test-usb.ps1"))
$includedC = @{}
foreach ($m in [regex]::Matches($testText, '"(tests\\host\\[^"]+\.c)"')) {
    $u = Join-Path $Root $m.Groups[1].Value
    if (-not (Test-Path -LiteralPath $u -PathType Leaf)) { continue }
    foreach ($i in [regex]::Matches([System.IO.File]::ReadAllText($u), '(?m)^\s*#\s*include\s+"\.\./\.\./(src/[^"]+\.c)"')) {
        $includedC[$i.Groups[1].Value.Replace("/", "\").ToLowerInvariant()] = $true
    }
}
$srcDir = Join-Path $Root "src"
foreach ($f in (Get-ChildItem -LiteralPath $srcDir -Recurse -File -Force)) {
    $rel = $f.FullName.Substring($Root.Length + 1)
    $parts = $rel.Split("\")
    # What a toolchain writes beside its source is no source (.gitignore).
    if (@($parts | Where-Object { @("obj", "objchk", "objfre", "out") -contains $_.ToLowerInvariant() }).Count -gt 0) { continue }
    if ($f.Name -eq "README.md" -or $rel -eq "src\ARRIVAL-xhci98.tsv") { continue }
    # A header is built through the units that include it: one in
    # src\include, or beside a unit of build-usb.ps1.
    if ($f.Extension -eq ".h" -and $parts.Count -eq 3 -and ($parts[1] -eq "include" -or $unitsText.Contains('"src\' + $parts[1] + '\'))) { continue }
    if ($f.Extension -eq ".h" -and $checkedHeaders.ContainsKey(([System.IO.Path]::GetFullPath($f.FullName)).ToLowerInvariant())) { continue }
    if ($f.Extension -eq ".c" -and $unitsText.Contains("`"$rel`"")) { continue }
    if ($f.Extension -eq ".c" -and $includedC.ContainsKey($rel.ToLowerInvariant())) { continue }
    $unbuilt += $rel
}
if ($unbuilt.Count -gt 0) {
    Write-Host "These files under src\ are built by no step of this build; a folder holding anything but its README stops the build until its build step is written (roadmap task 0.2):"
    foreach ($u in $unbuilt) { Write-Host "  $u" }
    Stop-Build "the folders' builds" 1
}
Write-Host "OK: every file under src\ is built by a step of this build"

Invoke-Ps "host tests (scripts\test-usb.ps1)" (Join-Path $Root "scripts\test-usb.ps1")
Invoke-Ps "per-unit compiles and the link on the four toolchains (scripts\build-usb.ps1)" (Join-Path $Root "scripts\build-usb.ps1")
Invoke-Ps "the contract's compile-only checks (tests\compile\build-contract.ps1)" (Join-Path $Root "tests\compile\build-contract.ps1")
Invoke-Ps "identifier lengths (scripts\check-idlen.ps1)" (Join-Path $Root "scripts\check-idlen.ps1")
Invoke-Ps "RDCUQUAL: its build.cmd with its host suites, Open Watcom (scripts\build-rdcuqual.ps1)" (Join-Path $Root "scripts\build-rdcuqual.ps1")
Invoke-Ps "the VxD helpers' compile check (scripts\build-vxdh.ps1)" (Join-Path $Root "scripts\build-vxdh.ps1")

Invoke-Ps "arrival hash check: working-file SHA-256 and Git blob IDs" (Join-Path $Root "scripts\refresh-arrival-sha.ps1") @("-Root", $Root, "-Check")

Invoke-Ps "the VxD waits' test images (scripts\build-vxdwait.ps1)" (Join-Path $Root "scripts\build-vxdwait.ps1")

Write-Host ""
if ($SkipSelfTests) {
    Write-Host "BUILD PASSED, SELF-TESTS SKIPPED (-SkipSelfTests): the checks were not shown to catch faults on this run"
} else {
    Write-Host "BUILD PASSED"
}
exit 0
