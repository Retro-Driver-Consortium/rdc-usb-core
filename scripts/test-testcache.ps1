# test-testcache.ps1 - the cases of testcache.ps1 (beside this script), on files
# of their own and a stand-in toolchain: a test program whose inputs
# are unchanged is reused; a changed header it includes (its own, or a system
# header found through INCLUDE, that of this process or that of the compiler's
# own environment), a changed library in LIB or under lib386, a changed file
# beside the compiler or in a toolchain folder, a changed command line, the
# force switch and RDCU_REBUILD=1 each make it build again; an #include of a
# macro is never reused; a stamp is written only after a build that made the
# image. Also: a header reached through an included file of any name, or found
# in an enclosing file's folder, is stamped; a preprocessor line not read with
# confidence, a response file, a forced include or FORCE gives no stamp;
# toolchain bytes replaced with their length and time kept are seen; an image
# or log not the one the stamp was written for is not reused; the stamp is
# written whole; the owning handle keeps out another runner until the run
# ends.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File <folder>\test-testcache.ps1
#       [-WorkDir <dir>] [-Compiler msvc6,ow]
#
# -Compiler checks relative runner output, VxD image reuse and separate
# SMBIOS objects with each named kit.
# RDCU_REBUILD, INCLUDE, LIB, WATCOM and the variables that steer the compiler
# are cleared by the cases themselves, whatever the caller's environment holds,
# and put back at the end. Exit 0 when every case behaved as expected; 1
# otherwise.

param([string]$WorkDir = "", [ValidateSet("msvc6", "ow")][string[]]$Compiler = @())

$ErrorActionPreference = "Stop"
Set-StrictMode -Version 2.0
. (Join-Path $PSScriptRoot "testcache.ps1")
. (Join-Path $PSScriptRoot "powershell-quote.ps1")
. (Join-Path $PSScriptRoot "host-test-manifest.ps1")
if ($WorkDir -eq "") { $WorkDir = [System.IO.Path]::GetTempPath() }
$WorkDir = Get-TestImagePath $WorkDir
$cd = Join-Path $WorkDir ("rdcu-testcache-" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $cd | Out-Null
$cleared = @("RDCU_REBUILD", "INCLUDE", "LIB", "WATCOM", "CL", "_CL_", "LINK", "WCL", "WCL386", "WCC", "WCC386", "WLINK", "FORCE")
$saved = @{}
foreach ($n in $cleared) {
    $saved[$n] = [System.Environment]::GetEnvironmentVariable($n)
    [System.Environment]::SetEnvironmentVariable($n, $null)
}
$tc = Join-Path $PSScriptRoot "testcache.ps1"
$ps = (Get-Process -Id $PID).Path
$script:failed = 0
$script:cases = 0
function Report([string]$What, [bool]$Ok) {
    $script:cases++
    if ($Ok) { Write-Host "ok: $What" } else { Write-Host "FAILED: $What"; $script:failed++ }
}
function Write-Ascii([string]$Path, [string]$Text) {
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Path) | Out-Null
    [System.IO.File]::WriteAllBytes($Path, [System.Text.Encoding]::ASCII.GetBytes($Text))
}
function Test-Changes([string]$What, [string]$Path, [string]$Text, [scriptblock]$Stamp) {
    # The stamp $Stamp gives is another once $Path holds $Text.
    $before = & $Stamp
    $old = [System.IO.File]::ReadAllBytes($Path)
    Write-Ascii $Path $Text
    $after = & $Stamp
    [System.IO.File]::WriteAllBytes($Path, $old)
    Report $What (($before -ne "") -and ($after -ne "") -and ($before -ne $after) -and ((& $Stamp) -eq $before))
}
function Test-ResourceWarningGate {
    # Each stand-in succeeds and emits a warning on one of the two streams.
    function rc.exe { Write-Error "host-test.rc(1): warning RC4005: fixture" }
    function wrc.exe { "host-test.rc(1): Warning! W100: fixture" }
    $LASTEXITCODE = 0
    foreach ($watcom in @($false, $true)) {
        $warning = if ($watcom) { "Warning! W100" } else { "warning RC4005" }
        $rejected = $false
        try {
            New-HostTestResource (Join-Path $cd "fixture.exe") -Watcom:$watcom | Out-Null
        } catch {
            $rejected = $_.Exception.Message -like "Manifest resource compiler warning*$warning*"
        }
        Report "a successful resource compile emitting $warning is rejected" $rejected
    }
}

function Test-ConverterWarningGate {
    function rc.exe { $global:LASTEXITCODE = 0 }
    function Get-Command { @{ Source = $fixtureCl } }
    $fixtureCl = Join-Path $cd "cl.exe"
    $fixture = Join-Path $cd "cvtres.cmd"
    # Use a batch stand-in so the fixture exercises native streams and exit codes.
    Set-Alias -Name (Join-Path $cd "CVTRES.EXE") -Value $fixture
    foreach ($stream in @("stdout", "stderr")) {
        $diagnostic = if ($stream -eq "stdout") { "CVTRES : warning CVT4001: fixture" } else { "CVTRES : warning LNK4001: fixture" }
        $redirect = if ($stream -eq "stderr") { " 1>&2" } else { "" }
        Write-Ascii $fixture "@echo off`r`necho $diagnostic$redirect`r`nexit /b 0`r`n"
        $rejected = $false
        try {
            Invoke-HostTestCl (Join-Path $cd "fixture.exe")
        } catch {
            $rejected = $_.Exception.Message -like "Manifest resource converter warning*$diagnostic*"
        }
        Report "a successful resource conversion emitting a warning on $stream is rejected" $rejected
    }

    Write-Ascii $fixture "@exit /b 7`r`n"
    $rejected = $false
    try {
        Invoke-HostTestCl (Join-Path $cd "fixture.exe")
    } catch {
        $rejected = $_.Exception.Message -like "Could not convert the manifest resource*(exit 7)."
    }
    Report "a resource converter failing without a warning is rejected" $rejected
}

try {
    Test-ResourceWarningGate
    Test-ConverterWarningGate
    $src = Join-Path $cd "src"
    $kit = Join-Path $cd "kit"
    $ch = Join-Path $src "dep.h"
    $cs = Join-Path $src "prog.c"
    $ce = Join-Path $src "prog.exe"
    $cc = Join-Path $kit "bin\cc.exe"
    Write-Ascii $ch "#define DEP 1`r`n"
    Write-Ascii $cs "#include `"dep.h`"`r`n#include <sys.h>`r`nint main(void) { return DEP + SYS; }`r`n"
    Write-Ascii $ce "image"
    Write-Ascii $cc "compiler"
    Write-Ascii (Join-Path $kit "bin\c2.dll") "pass two"
    Write-Ascii (Join-Path $kit "bin\cc.cfg") "-opt 1"
    Write-Ascii (Join-Path $kit "extra\helper.dll") "helper 1"
    Write-Ascii (Join-Path $kit "inc\sys.h") "#define SYS 1`r`n"
    Write-Ascii (Join-Path $kit "inc2\sys.h") "#define SYS 2`r`n"
    Write-Ascii (Join-Path $kit "lib\libc.lib") "library 1"
    $kenv = @{ INCLUDE = (Join-Path $kit "inc"); LIB = (Join-Path $kit "lib") }
    $stampOf = { Get-TestStamp $cc @($cs) @() "-W3" -ToolDirs @(Join-Path $kit "extra") -Environment $kenv }

    $s1 = & $stampOf
    Set-TestStamp $ce $s1 ([DateTime]::UtcNow.AddMinutes(-1)) 0
    Report "a test program whose inputs are unchanged is reused" ((Test-TestReuse $ce $s1) -and (Test-Path -LiteralPath $ce))
    Test-Changes "a test program is built again when a header it includes changes" $ch "#define DEP 2`r`n" $stampOf
    Report "a test program is built again when its command line changes" ((Get-TestStamp $cc @($cs) @() "-W4" -ToolDirs @(Join-Path $kit "extra") -Environment $kenv) -ne $s1)
    Report "a test program is built again when the force switch is given" (-not (Test-TestReuse $ce $s1 -Rebuild))
    Write-Ascii $ce "image"
    Set-TestStamp $ce $s1 ([DateTime]::UtcNow.AddMinutes(-1)) 0
    $env:RDCU_REBUILD = "1"
    $forced = -not (Test-TestReuse $ce $s1)
    $env:RDCU_REBUILD = $null
    Report "a test program is built again when RDCU_REBUILD=1 is in the environment" $forced

    # The system headers, through the compiler's environment and through this process's.
    Test-Changes "a test program is built again when a system header it includes through INCLUDE changes" (Join-Path $kit "inc\sys.h") "#define SYS 3`r`n" $stampOf
    $env:INCLUDE = Join-Path $kit "inc"
    $plain = { Get-TestStamp $cc @($cs) @() "-W3" }
    Test-Changes "a test program is built again when a system header found through this process's INCLUDE changes" (Join-Path $kit "inc\sys.h") "#define SYS 4`r`n" $plain
    $env:INCLUDE = Join-Path $kit "inc2"
    $env2 = @{ INCLUDE = (Join-Path $kit "inc"); LIB = (Join-Path $kit "lib") }
    Test-Changes "the compiler's own environment is stamped, not this process's: its INCLUDE's header counts" (Join-Path $kit "inc\sys.h") "#define SYS 5`r`n" { Get-TestStamp $cc @($cs) @() "-W3" -Environment $env2 }
    $c1 = Get-TestStamp $cc @($cs) @() "-W3" -Environment @{ INCLUDE = (Join-Path $kit "inc") }
    $c2 = Get-TestStamp $cc @($cs) @() "-W3" -Environment @{ INCLUDE = (Join-Path $kit "inc2") }
    Report "the compiler's own INCLUDE, not this process's, selects the system header that is stamped" ($c1 -ne $c2)
    $env:INCLUDE = $null

    # The libraries and the toolchain.
    Test-Changes "a test program is built again when a library in LIB changes" (Join-Path $kit "lib\libc.lib") "library 2" $stampOf
    Test-Changes "a test program is built again when the compiler's image changes" $cc "compiler 2" $stampOf
    Test-Changes "a test program is built again when a pass beside the compiler changes" (Join-Path $kit "bin\c2.dll") "pass 2" $stampOf
    Test-Changes "a test program is built again when a configuration file beside the compiler changes" (Join-Path $kit "bin\cc.cfg") "-opt 2" $stampOf
    Test-Changes "a test program is built again when a file of a toolchain folder given changes" (Join-Path $kit "extra\helper.dll") "helper 2" $stampOf
    $before = & $stampOf
    Write-Ascii (Join-Path $kit "bin\new.dll") "new"
    $after = & $stampOf
    Remove-Item -LiteralPath (Join-Path $kit "bin\new.dll")
    Report "a test program is built again when a file is added beside the compiler" ($before -ne $after)
    $ow = Join-Path $cd "watcom"
    $wcl = Join-Path $ow "binnt\wcl386.exe"
    Write-Ascii $wcl "wcl386"
    Write-Ascii (Join-Path $ow "binw\wlsystem.lnk") "system begin nt"
    Write-Ascii (Join-Path $ow "lib386\nt\clib3r.lib") "clib 1"
    $owStamp = { Get-TestStamp $wcl @($cs) @() "-zq" -Environment @{ WATCOM = $ow; INCLUDE = (Join-Path $kit "inc") } }
    Test-Changes "an Open Watcom test program is built again when a library under lib386 changes" (Join-Path $ow "lib386\nt\clib3r.lib") "clib 2" $owStamp
    Test-Changes "an Open Watcom test program is built again when its linker's system file in binw changes" (Join-Path $ow "binw\wlsystem.lnk") "system begin nt 2" $owStamp

    # An #include of a macro.
    $cm = Join-Path $src "macro.c"
    Write-Ascii $cm "#define HDR `"dep.h`"`r`n#include HDR`r`nint main(void) { return DEP; }`r`n"
    $sm = Get-TestStamp $cc @($cm) @() "-W3" -Environment $kenv
    $me = Join-Path $src "macro.exe"
    Write-Ascii $me "image"
    Set-TestStamp $me $sm ([DateTime]::UtcNow.AddMinutes(-1)) 0
    Report "a test program that includes a macro is never reused, and gets no stamp" (($sm -eq "") -and -not (Test-Path -LiteralPath "$me.stamp") -and -not (Test-TestReuse $me $sm))

    # The stamp only after a build that made the image.
    Write-Ascii $ce "old image"
    (Get-Item -LiteralPath $ce).LastWriteTimeUtc = [DateTime]::UtcNow.AddHours(-1)
    $since = [DateTime]::UtcNow
    Set-TestStamp $ce $s1 $since 0
    Report "an older image that a build did not replace is not built by it, and gets no stamp" (-not (Test-TestBuilt $ce $since 0) -and -not (Test-Path -LiteralPath "$ce.stamp"))
    $since = [DateTime]::UtcNow.AddSeconds(-5)
    Write-Ascii $ce "new image"
    Set-TestStamp $ce $s1 $since 2
    Report "an image from a build that failed gets no stamp" (-not (Test-TestBuilt $ce $since 2) -and -not (Test-Path -LiteralPath "$ce.stamp"))
    Set-TestStamp $ce $s1 $since 0
    Report "an image from a build that succeeded gets its stamp" ((Test-TestBuilt $ce $since 0) -and (Test-Path -LiteralPath "$ce.stamp") -and (Test-TestReuse $ce $s1))

    # Includes followed whatever the included file's name, through every file in turn.
    $cx = Join-Path $src "chain.c"
    Write-Ascii $cx "#include `"defs.inl`"`r`nint main(void) { return CFG; }`r`n"
    Write-Ascii (Join-Path $src "defs.inl") "#include `"config.h`"`r`n"
    Write-Ascii (Join-Path $src "config.h") "#define CFG 1`r`n"
    $chainOf = { Get-TestStamp $cc @($cx) @() "-W3" -Environment $kenv }
    Test-Changes "a header reached through an included file of another name (.inl) is stamped" (Join-Path $src "config.h") "#define CFG 2`r`n" $chainOf
    Write-Ascii (Join-Path $src "defs.inl") "#define H `"config.h`"`r`n#include H`r`n"
    Report "an include of a macro inside an included file of another name gives no stamp" ((& $chainOf) -eq "")
    Write-Ascii (Join-Path $src "defs.inl") "#include `"config.h`"`r`n"
    # A preprocessor line not read with confidence gives no stamp; a line splice is joined.
    $cq = Join-Path $src "odd.c"
    foreach ($form in @("#/**/include `"config.h`"", "# /* x */ include `"config.h`"", "#include /* x */ `"config.h`"",
            "??=include `"config.h`"", "%:include `"config.h`"", "#import `"config.h`"", "#include_next <config.h>",
            "#pragma include_alias(`"a.h`", `"config.h`")", "#/* open`r`n*/include `"config.h`"")) {
        Write-Ascii $cq "$form`r`nint main(void) { return 0; }`r`n"
        Report "a line read without confidence as an include gives no stamp: $($form -replace "`r`n", ' ')" ((Get-TestStamp $cc @($cq) @() "-W3" -Environment $kenv) -eq "")
    }
    Write-Ascii $cq "#\`r`ninclude `"config.h`"`r`nint main(void) { return CFG; }`r`n"
    Test-Changes "an include split by a line splice is followed" (Join-Path $src "config.h") "#define CFG 3`r`n" { Get-TestStamp $cc @($cq) @() "-W3" -Environment $kenv }
    # MSVC looks for a quoted include in the folders of the files that enclose its includer.
    Write-Ascii (Join-Path $src "outer.c") "#include `"sub\a.h`"`r`nint main(void) { return B; }`r`n"
    Write-Ascii (Join-Path $src "sub\a.h") "#include `"b.h`"`r`n"
    Write-Ascii (Join-Path $src "b.h") "#define B 1`r`n"
    Test-Changes "a quoted include found in an enclosing file's folder is stamped" (Join-Path $src "b.h") "#define B 2`r`n" { Get-TestStamp $cc @(Join-Path $src "outer.c") @() "-W3" -Environment $kenv }

    # A file named only inside an option gives no stamp.
    Report "a response file on the command line gives no stamp" ((Get-TestStamp $cc @($cs) @() "-W3 @opts.rsp" -Environment $kenv) -eq "")
    Report "a forced include on the command line gives no stamp" ((Get-TestStamp $cc @($cs) @() "-W3 /FIforced.h" -Environment $kenv) -eq "")
    Report "a forced include in CL gives no stamp" ((Get-TestStamp $cc @($cs) @() "-W3" -Environment @{ INCLUDE = $kenv.INCLUDE; CL = "/FIforced.h" }) -eq "")
    Report "a response file in CL gives no stamp" ((Get-TestStamp $cc @($cs) @() "-W3" -Environment @{ INCLUDE = $kenv.INCLUDE; CL = "@opts.rsp" }) -eq "")
    Report "a forced include in WCL386 gives no stamp" ((Get-TestStamp $cc @($cs) @() "-W3" -Environment @{ INCLUDE = $kenv.INCLUDE; WCL386 = "-fi=forced.h" }) -eq "")
    Report "a FORCE variable gives no stamp" ((Get-TestStamp $cc @($cs) @() "-W3" -Environment @{ INCLUDE = $kenv.INCLUDE; FORCE = "forced.h" }) -eq "")
    $env:CL = "/FIforced.h"
    $clStamp = Get-TestStamp $cc @($cs) @() "-W3"
    $env:CL = $null
    Report "a forced include in this process's CL gives no stamp" ($clStamp -eq "")

    # Toolchain bytes replaced with the file's length and time kept are seen in the same process.
    $old = Join-Path $kit "bin\old.dll"
    Write-Ascii $old "old bytes"
    $t = [DateTime]::UtcNow.AddHours(-2)
    (Get-Item -LiteralPath $old).LastWriteTimeUtc = $t
    $b1 = & $stampOf
    Write-Ascii $old "new bytes"
    (Get-Item -LiteralPath $old).LastWriteTimeUtc = $t
    $b2 = & $stampOf
    Report "toolchain bytes replaced with the same length and time change the stamp in the same process" ($b1 -ne $b2)
    Remove-Item -LiteralPath $old

    # The image and log bound into the stamp.
    $s1 = & $stampOf
    $cl = Join-Path $src "prog.build.log"
    Write-Ascii $ce "image A"
    Write-Ascii $cl "log A"
    Set-TestStamp $ce $s1 ([DateTime]::UtcNow.AddMinutes(-1)) 0 $cl
    Write-Ascii $ce "image B"
    Report "an image that is not the one its stamp was written for is not reused" (-not (Test-TestReuse $ce $s1 $cl))
    Write-Ascii $ce "image A"
    Set-TestStamp $ce $s1 ([DateTime]::UtcNow.AddMinutes(-1)) 0 $cl
    Write-Ascii $cl "log B"
    Report "a log that is not the one its stamp was written for is not reused" (-not (Test-TestReuse $ce $s1 $cl))
    Write-Ascii $ce "image A"
    Write-Ascii $cl "log A"
    Set-TestStamp $ce $s1 ([DateTime]::UtcNow.AddMinutes(-1)) 0 $cl
    Report "the stamp is written whole: the image's and log's lines beside the inputs', no temporary left" `
        ((@([System.IO.File]::ReadAllLines("$ce.stamp")).Count -eq 3) -and (@(Get-ChildItem -LiteralPath $src | Where-Object { $_.Name -like "prog.exe.stamp.*.tmp" }).Count -eq 0) -and (Test-TestReuse $ce $s1 $cl))

    $blockedExe = Join-Path $src "x.exe"
    New-Item -ItemType Directory -Path "$blockedExe.lock" | Out-Null
    $threw = $false
    $timer = [Diagnostics.Stopwatch]::StartNew()
    $lock = $null
    try {
        $lock = Enter-TestLock $blockedExe 5
    } catch {
        $threw = $true
    } finally {
        $timer.Stop()
        if ($lock -is [IO.FileStream]) { $lock.Dispose() }
    }
    Report ("a directory at the lock path throws in under 1 s ({0:N3} s)" -f $timer.Elapsed.TotalSeconds) (
        $threw -and $timer.Elapsed.TotalSeconds -lt 1)

    & {
        # Inject a disk-full error at open without depending on a filesystem or locale.
        $message = "lock file disk-full fixture"
        function Open-TestLockFile([string]$Path) {
            throw [IO.IOException]::new($message, [int]0x80070070)
        }
        $failure = $null
        $timer = [Diagnostics.Stopwatch]::StartNew()
        try {
            Enter-TestLock (Join-Path $src "disk-full.exe") 5
        } catch {
            $failure = $_.Exception
        } finally {
            $timer.Stop()
        }
        Report ("a non-sharing I/O error escapes unchanged in under 1 s ({0:N3} s)" -f $timer.Elapsed.TotalSeconds) (
            $failure -is [IO.IOException] -and $failure.Message -ceq $message -and
            $failure.HResult -eq [int]0x80070070 -and $timer.Elapsed.TotalSeconds -lt 1)
    }

    $le = Join-Path $src ("writer's" + [char]0x2019 + " image.exe")
    $quotedCache = ConvertTo-SingleQuotedContent $tc
    $probe = "& { . '$quotedCache'; if (Enter-TestLock '$(ConvertTo-SingleQuotedContent $le)' 0) { exit 0 } else { exit 3 } }"
    Write-Ascii "$le.lock" "left"
    $lock = Enter-TestLock $le 0
    try {
        & $ps -NoProfile -Command $probe
        $held = $LASTEXITCODE
        $nestedBlocked = & {
            . $tc
            $nestedLock = Enter-TestLock $le 0
            try { $null -eq $nestedLock }
            finally { if ($null -ne $nestedLock) { $nestedLock.Dispose() } }
        }
        & $ps -NoProfile -Command $probe
        $stillHeld = $LASTEXITCODE
        Report "an invoked scope cannot acquire or release its caller's lock" ($nestedBlocked -and $stillHeld -eq 3)
        [void](Test-TestReuse $le $s1)
        Write-Ascii $le "built image"
        Set-TestStamp $le $s1 ([DateTime]::UtcNow.AddSeconds(-5)) 0
        $reused = Test-TestReuse $le $s1
        & $ps -NoProfile -Command $probe
        Report "the owning handle keeps the lock across the build, stamp and reuse" ($held -eq 3 -and $reused -and $LASTEXITCODE -eq 3)
    } finally {
        if ($null -ne $lock) { $lock.Dispose() }
    }
    & $ps -NoProfile -Command $probe
    Report "a stale lock file can be taken after the owning handle closes" ($LASTEXITCODE -eq 0)

    # A new writer can hold the file while it still names the previous owner.
    Write-Ascii "$le.lock" "PID $PID"
    $ready = Join-Path $cd "writer.ready"
    $retry = Join-Path $cd "contender.retry"
    $writerCommand = @"
`$ErrorActionPreference = 'Stop'
`$handle = [IO.File]::Open('$(ConvertTo-SingleQuotedContent $le).lock', 'Open', 'ReadWrite', 'Read')
try {
    [IO.File]::WriteAllText('$(ConvertTo-SingleQuotedContent $ready)', 'ready')
    `$deadline = [DateTime]::UtcNow.AddSeconds(30)
    while (-not [IO.File]::Exists('$(ConvertTo-SingleQuotedContent $retry)') -and [DateTime]::UtcNow -lt `$deadline) {
        Start-Sleep -Milliseconds 50
    }
    if (-not [IO.File]::Exists('$(ConvertTo-SingleQuotedContent $retry)')) {
        throw 'Lock contender did not retry'
    }
} finally {
    `$handle.Dispose()
}
"@
    $encoded = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($writerCommand))
    $writer = Start-Process -FilePath $ps -ArgumentList "-NoProfile -NonInteractive -EncodedCommand $encoded" -WindowStyle Hidden -PassThru
    $contender = $null
    try {
        $deadline = [DateTime]::UtcNow.AddSeconds(10)
        while (-not (Test-Path -LiteralPath $ready) -and -not $writer.WaitForExit(50) -and [DateTime]::UtcNow -lt $deadline) {}
        if (-not (Test-Path -LiteralPath $ready) -or $writer.HasExited) { throw "Lock writer did not become ready" }
        $owner = $null
        $timer = [Diagnostics.Stopwatch]::StartNew()
        $contender = Enter-TestLock $le 1 ([ref]$owner)
        Report "a stale PID matching the contender is advisory and does not short-circuit the wait" (
            $null -eq $contender -and $owner -eq "PID $PID" -and $timer.Elapsed.TotalSeconds -ge 1)
        $owner = $null
        $timer.Restart()
        $holder = [ref]$owner
        $contender = & {
            function Start-Sleep([int]$Milliseconds) {
                # Enter-TestLock reaches this sleep only after deciding to retry.
                [IO.File]::WriteAllText($retry, "retry")
                Microsoft.PowerShell.Utility\Start-Sleep -Milliseconds $Milliseconds
            }
            Enter-TestLock $le 5 $holder
        }
        $timer.Stop()
        Report ("a waiting contender acquires after the writer releases ({0:N3} s)" -f $timer.Elapsed.TotalSeconds) (
            $contender -is [IO.FileStream] -and $owner -eq "PID $PID" -and $timer.Elapsed.TotalSeconds -lt 5)
    } finally {
        if ($null -ne $contender) { $contender.Dispose() }
        if (-not $writer.HasExited -and -not [IO.File]::Exists($retry)) { $writer.Kill() }
        if (-not $writer.WaitForExit(5000)) { $writer.Kill(); [void]$writer.WaitForExit(5000) }
        $writer.Dispose()
    }

    $rel = "relative\probe's" + [char]0x2019 + " image.exe"
    $absolute = Join-Path $cd $rel
    $processDir = Join-Path $cd "process"
    New-Item -ItemType Directory -Path $processDir | Out-Null
    $oldProcessDir = [Environment]::CurrentDirectory
    Push-Location -LiteralPath $cd
    try {
        [Environment]::CurrentDirectory = $processDir
        if ((Get-Location).Path -eq [Environment]::CurrentDirectory) { throw "Expected distinct working directories" }
        $relativeLock = Enter-TestLock $rel 0
        try {
            $relativeProbe = "& { . '$quotedCache'; if (Enter-TestLock '$(ConvertTo-SingleQuotedContent $absolute)' 0) { exit 0 } else { exit 3 } }"
            & $ps -NoProfile -Command $relativeProbe
            Report "a relative lock contends with its absolute path at the PowerShell location" ($null -ne $relativeLock -and $LASTEXITCODE -eq 3)
        } finally {
            if ($null -ne $relativeLock) { $relativeLock.Dispose() }
        }
    } finally {
        [Environment]::CurrentDirectory = $oldProcessDir
        Pop-Location
    }

    if ($Compiler.Count -gt 0) {
        # The stand-in cases clear WATCOM. Use the real kit for the runner cases.
        $env:WATCOM = $saved["WATCOM"]
        if (-not $env:WATCOM) { $kitDir = Join-Path (Split-Path -Parent $PSScriptRoot) "tools\watcom"; if (Test-Path -LiteralPath $kitDir) { $env:WATCOM = $kitDir } }
        $runner = Join-Path $PSScriptRoot "test-usb.ps1"
        $compilerList = ($Compiler | ForEach-Object { "'$_'" }) -join ","
        $command = @"
`$ErrorActionPreference = 'Stop'
`$ProgressPreference = 'SilentlyContinue'
Set-Location -LiteralPath '$(ConvertTo-SingleQuotedContent $cd)'
[Environment]::CurrentDirectory = '$(ConvertTo-SingleQuotedContent $processDir)'
if ((Get-Location).Path -eq [Environment]::CurrentDirectory) { throw 'Expected distinct working directories' }
& '$(ConvertTo-SingleQuotedContent $runner)' -Compiler $compilerList -Rebuild -Suite test_vxd_pci,test_cm_oscs,test_cm_oscs_rel -Out relative-build 6>&1 | ForEach-Object { [string]`$_ }
exit `$LASTEXITCODE
"@
        $encoded = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($command))
        $output = & $ps -NoProfile -OutputFormat Text -EncodedCommand $encoded
        $code = $LASTEXITCODE
        $rerun = $command.Replace('-Rebuild -Suite test_vxd_pci,test_cm_oscs,test_cm_oscs_rel', '-Suite test_vxd_pci')
        $encoded = [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($rerun))
        $reuseOutput = & $ps -NoProfile -OutputFormat Text -EncodedCommand $encoded
        $reuseCode = $LASTEXITCODE
        foreach ($c in $Compiler) {
            $build = Join-Path $cd "relative-build\$c"
            Report "$c runner builds the VxD suite at the relative PowerShell output path" (
                $code -eq 0 -and "$c test_vxd_pci`: exit 0, 0 build warnings" -in $output -and
                (Test-Path -LiteralPath (Join-Path $build "test_vxd_pci.exe")) -and
                (Test-Path -LiteralPath (Join-Path $build "test_vxd_pci\rdcvswt.obj")) -and
                -not (Test-Path -LiteralPath (Join-Path $processDir "relative-build")))
            Report "$c runner reuses the VxD image on an unchanged run" (
                $reuseCode -eq 0 -and "   $c\test_vxd_pci.exe: reused (inputs unchanged)" -in $reuseOutput)
            $normal = Join-Path $build "test_cm_oscs\test_cm_oscs.obj"
            $release = Join-Path $build "test_cm_oscs_rel\test_cm_oscs.obj"
            Report "$c SMBIOS suites retain separate objects built with different defines" (
                "$c test_cm_oscs`: exit 0, 0 build warnings" -in $output -and
                "$c test_cm_oscs_rel`: exit 0, 0 build warnings" -in $output -and
                (Test-Path -LiteralPath $normal) -and (Test-Path -LiteralPath $release) -and
                (Get-FileHash -LiteralPath $normal).Hash -ne (Get-FileHash -LiteralPath $release).Hash)
        }
        if ($script:failed -gt 0) { ($output + $reuseOutput) | ForEach-Object { Write-Host $_ } }
    }
} finally {
    foreach ($n in $cleared) { [System.Environment]::SetEnvironmentVariable($n, $saved[$n]) }
    Remove-Item -LiteralPath $cd -Recurse -Force -ErrorAction SilentlyContinue
}
Write-Host ("test-testcache: {0} cases, {1} failed" -f $script:cases, $script:failed)
if ($script:failed -gt 0) { exit 1 }
exit 0
