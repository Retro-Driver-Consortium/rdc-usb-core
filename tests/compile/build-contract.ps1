# build-contract.ps1 - the compile-only checks of the host contract's first
# form (src\include\rdcuhost.h, design record 0006, "The header's first
# form") and of its fake host (tests\host\fakehost.c), with each toolchain the
# cores must build on, at the strictest warning level each takes for a file
# that includes no kit header:
#
#   msvc6  MSVC 6.0, x86: contract_host.c with -Za -W4 -WX (and the DDK's
#          -Gz -Zp8)
#   wdk71  WDK 7.1's amd64 compiler: contract_host.c with -Za -W4 -WX;
#          contract_ntkit.c with WDK 7.1's ntddk.h, -W3 -WX
#   ow     Open Watcom 2's wcc386, 32-bit flat: contract_host.c with
#          rdc-usb-dos's core flags (-mf -s -zl -ox -wx -we -zp4 -ei) and
#          -za, and again with the default packing and enum size
#   nt4    MSVC 6.0 with the NT 4.0 DDK: contract_ntkit.c, -W3 -WX
#   w2k    MSVC 6.0 with the Windows 2000 DDK: contract_ntkit.c, -W3 -WX
#
# The fake host (roadmap task 1.6; question 490) on each: fakehost.c with
# msvc6 (-W4 -WX), wdk71 (-W4 -WX) and ow (at both packings), and on nt4, w2k
# and wdk71 fakehost_ntkit.c, which is fakehost.c after the kit's ntddk.h, with
# the flags of contract_ntkit.c. The fake uses the C library of its compiler
# (stdlib.h, string.h), so no -Za there.
#
# The cores' side of the front of several cores (0.10; design record 0057,
# section 4): core_table.c, which includes rdcucore.h, with the flags of
# contract_host.c, once on msvc6 and wdk71 and at both packings on ow.
#
# contract_host.c is compiled twice per leg: as it stands, and with
# RDCU_TEST_BUILD and RDCU_REG_INLINE defined. Its layout assertions hold the
# x86 legs (msvc6, ow at both packings) to the same sizes and offsets, and
# the amd64 leg to its own. contract_ntkit.c includes ntddk.h, the shared
# layer's usbnt.h and rdcuhost.h together. Nothing is linked or run.
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File tests\compile\build-contract.ps1
#       [-Kit msvc6,wdk71,ow,nt4,w2k] [-Out <dir>]
#
# Kits by environment variable, as scripts\build-usb.ps1 takes them (no
# default path; a kit not given is reported not found and its leg skipped,
# which fails the run):
#   RDCU_MSVC6    MSVC 6.0's root (VC98, Common)
#   RDCU_NT4DDK   the NT 4.0 DDK's ddk folder (inc)
#   RDCU_W2KDDK   the Windows 2000 DDK's root (inc\ddk, inc)
#   RDCU_WDK71    WDK 7.1's root (bin\x86\amd64, inc\ddk, inc\api, inc\crt)
#   WATCOM        Open Watcom 2's root (binnt64 or binnt, h)
#
# Objects and logs go to -Out (default out\contract, git-ignored). Exit 0
# when every compile of every kit asked for succeeded with no warning; 1
# otherwise.

[CmdletBinding()]
param(
    [ValidateSet("msvc6", "wdk71", "ow", "nt4", "w2k")]
    [string[]]$Kit = @("msvc6", "wdk71", "ow", "nt4", "w2k"),
    [string]$Out = ""
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version 2.0
$Root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot "..\..")).Path
# Kits: a variable that is set wins; else the kit linked into tools\ (docs\build-and-test.md).
if (-not $env:RDCU_MSVC6) { foreach ($kitName in @("MSVC600", "msvc6")) { $kitDir = Join-Path $Root "tools\$kitName"; if (Test-Path -LiteralPath (Join-Path $kitDir "VC98\BIN\CL.EXE")) { $env:RDCU_MSVC6 = $kitDir; break } } }
if (-not $env:WATCOM) { $kitDir = Join-Path $Root "tools\watcom"; if (Test-Path -LiteralPath $kitDir) { $env:WATCOM = $kitDir } }
if (-not $env:RDCU_NT4DDK) { $kitDir = Join-Path $Root "tools\nt4ddk"; if (Test-Path -LiteralPath (Join-Path $kitDir "inc")) { $env:RDCU_NT4DDK = $kitDir } }
if (-not $env:RDCU_W2KDDK) { $kitDir = Join-Path $Root "tools\ntddk"; if (Test-Path -LiteralPath (Join-Path $kitDir "inc\ddk")) { $env:RDCU_W2KDDK = $kitDir } }
if (-not $env:RDCU_WDK71) { $kitDir = Join-Path $Root "tools\WinDDK71"; if (Test-Path -LiteralPath (Join-Path $kitDir "bin\x86\amd64\cl.exe")) { $env:RDCU_WDK71 = $kitDir } }
if ($Out -eq "") { $Out = Join-Path $Root "out\contract" }
$Inc = Join-Path $Root "src\include"
$HostUnit = Join-Path $Root "tests\compile\contract_host.c"
$KitUnit = Join-Path $Root "tests\compile\contract_ntkit.c"
$FakeUnit = Join-Path $Root "tests\host\fakehost.c"
$FakeKitUnit = Join-Path $Root "tests\compile\fakehost_ntkit.c"
$CoreUnit = Join-Path $Root "tests\compile\core_table.c"
$FakeInc = Join-Path $Root "tests\host"
$Variants = @(@{ Name = "plain"; Defs = @() },
              @{ Name = "test"; Defs = @("RDCU_TEST_BUILD", "RDCU_REG_INLINE") })

# The NT 4.0 DDK's free build's x86 flags, as scripts\build-usb.ps1 has them.
$NtFlags = @("-nologo", "-c", "-W3", "-WX", "-Gz", "-Zp8", "-Gy", "-Oxs", "-Oy", "-GF", "-Zl", "-GX-",
    "-D_X86_=1", "-Di386=1", "-DSTD_CALL", "-DCONDITION_HANDLING=1", "-DNT_UP=1", "-DNT_INST=0",
    "-DWIN32=100", "-D_NT1X_=100", "-DWINNT=1", "-D_WIN32_WINNT=0x0400", "-DDEVL=1", "-DFPO=1",
    "-DNDEBUG")

# Each job: a compiler, its PATH, its arguments less the output and the
# source, how it names the object, and the source.
function Get-Jobs([string]$K) {
    $msvc = $env:RDCU_MSVC6
    $jobs = @()
    switch ($K) {
        "msvc6" {
            if (-not $msvc) { return }
            foreach ($v in $Variants) {
                $jobs += @{ Name = "contract_host.$($v.Name)"; Exe = (Join-Path $msvc "VC98\BIN\CL.EXE")
                    Path = "$msvc\VC98\BIN;$msvc\Common\MSDev98\Bin"
                    Args = @("-nologo", "-c", "-Za", "-W4", "-WX", "-Gz", "-Zp8", "-Zl", "-I$Inc") + @($v.Defs | ForEach-Object { "-D$_" })
                    Obj = { param($o) "-Fo$o" }; Src = $HostUnit }
            }
            $jobs += @{ Name = "core_table"; Exe = (Join-Path $msvc "VC98\BIN\CL.EXE")
                Path = "$msvc\VC98\BIN;$msvc\Common\MSDev98\Bin"
                Args = @("-nologo", "-c", "-Za", "-W4", "-WX", "-Gz", "-Zp8", "-Zl", "-I$Inc")
                Obj = { param($o) "-Fo$o" }; Src = $CoreUnit }
            $jobs += @{ Name = "fakehost"; Exe = (Join-Path $msvc "VC98\BIN\CL.EXE")
                Path = "$msvc\VC98\BIN;$msvc\Common\MSDev98\Bin"
                Args = @("-nologo", "-c", "-W4", "-WX", "-Gz", "-Zp8", "-Zl", "-I$Inc", "-I$FakeInc", "-I$msvc\VC98\INCLUDE")
                Obj = { param($o) "-Fo$o" }; Src = $FakeUnit }
        }
        "wdk71" {
            if (-not $env:RDCU_WDK71) { return }
            $w = $env:RDCU_WDK71
            foreach ($v in $Variants) {
                $jobs += @{ Name = "contract_host.$($v.Name)"; Exe = (Join-Path $w "bin\x86\amd64\cl.exe")
                    Path = "$w\bin\x86\amd64;$w\bin\x86"
                    Args = @("-nologo", "-c", "-Za", "-W4", "-WX", "-Zl", "-GS-", "-I$Inc") + @($v.Defs | ForEach-Object { "-D$_" })
                    Obj = { param($o) "-Fo$o" }; Src = $HostUnit }
            }
            $jobs += @{ Name = "core_table"; Exe = (Join-Path $w "bin\x86\amd64\cl.exe")
                Path = "$w\bin\x86\amd64;$w\bin\x86"
                Args = @("-nologo", "-c", "-Za", "-W4", "-WX", "-Zl", "-GS-", "-I$Inc")
                Obj = { param($o) "-Fo$o" }; Src = $CoreUnit }
            $jobs += @{ Name = "contract_ntkit"; Exe = (Join-Path $w "bin\x86\amd64\cl.exe")
                Path = "$w\bin\x86\amd64;$w\bin\x86"
                Args = @("-nologo", "-c", "-W3", "-WX", "-Zl", "-GS-", "-D_AMD64_", "-D_WIN64", "-DNDEBUG",
                    "-I$Inc", "-I$w\inc\ddk", "-I$w\inc\api", "-I$w\inc\crt")
                Obj = { param($o) "-Fo$o" }; Src = $KitUnit }
            $jobs += @{ Name = "fakehost"; Exe = (Join-Path $w "bin\x86\amd64\cl.exe")
                Path = "$w\bin\x86\amd64;$w\bin\x86"
                Args = @("-nologo", "-c", "-W4", "-WX", "-Zl", "-GS-", "-I$Inc", "-I$FakeInc", "-I$w\inc\api",
                    "-I$w\inc\crt")
                Obj = { param($o) "-Fo$o" }; Src = $FakeUnit }
            $jobs += @{ Name = "fakehost_ntkit"; Exe = (Join-Path $w "bin\x86\amd64\cl.exe")
                Path = "$w\bin\x86\amd64;$w\bin\x86"
                Args = @("-nologo", "-c", "-W3", "-WX", "-Zl", "-GS-", "-D_AMD64_", "-D_WIN64", "-DNDEBUG",
                    "-I$Inc", "-I$FakeInc", "-I$w\inc\ddk", "-I$w\inc\api", "-I$w\inc\crt")
                Obj = { param($o) "-Fo$o" }; Src = $FakeKitUnit }
        }
        "ow" {
            if (-not $env:WATCOM) { return }
            $bin = Join-Path $env:WATCOM "binnt64"
            if (-not (Test-Path -LiteralPath (Join-Path $bin "wcc386.exe"))) { $bin = Join-Path $env:WATCOM "binnt" }
            $packings = @(@{ Name = "zp4"; Args = @("-zp4", "-ei") }, @{ Name = "zp8"; Args = @("-zp8") })
            foreach ($p in $packings) {
                foreach ($v in $Variants) {
                    $jobs += @{ Name = "contract_host.$($p.Name).$($v.Name)"; Exe = (Join-Path $bin "wcc386.exe")
                        Path = $bin
                        Args = @("-q", "-bt=windows", "-mf", "-s", "-zl", "-ox", "-wx", "-we", "-za", "-I=$Inc") + $p.Args +
                            @($v.Defs | ForEach-Object { "-d$_" })
                        Obj = { param($o) "-fo=$o" }; Src = $HostUnit }
                }
                $jobs += @{ Name = "core_table.$($p.Name)"; Exe = (Join-Path $bin "wcc386.exe")
                    Path = $bin
                    Args = @("-q", "-bt=windows", "-mf", "-s", "-zl", "-ox", "-wx", "-we", "-za", "-I=$Inc") + $p.Args
                    Obj = { param($o) "-fo=$o" }; Src = $CoreUnit }
                $jobs += @{ Name = "fakehost.$($p.Name)"; Exe = (Join-Path $bin "wcc386.exe")
                    Path = $bin
                    Args = @("-q", "-bt=windows", "-mf", "-s", "-zl", "-ox", "-wx", "-we", "-I=$Inc", "-I=$FakeInc",
                        "-I=$($env:WATCOM)\h") + $p.Args
                    Obj = { param($o) "-fo=$o" }; Src = $FakeUnit }
            }
        }
        "nt4" {
            if (-not $msvc -or -not $env:RDCU_NT4DDK) { return }
            $jobs += @{ Name = "contract_ntkit"; Exe = (Join-Path $msvc "VC98\BIN\CL.EXE")
                Path = "$msvc\VC98\BIN;$msvc\Common\MSDev98\Bin"
                Args = $NtFlags + @("-I$Inc", "-I$($env:RDCU_NT4DDK)\inc", "-I$msvc\VC98\INCLUDE")
                Obj = { param($o) "-Fo$o" }; Src = $KitUnit }
            $jobs += @{ Name = "fakehost_ntkit"; Exe = (Join-Path $msvc "VC98\BIN\CL.EXE")
                Path = "$msvc\VC98\BIN;$msvc\Common\MSDev98\Bin"
                Args = $NtFlags + @("-I$Inc", "-I$FakeInc", "-I$($env:RDCU_NT4DDK)\inc", "-I$msvc\VC98\INCLUDE")
                Obj = { param($o) "-Fo$o" }; Src = $FakeKitUnit }
        }
        "w2k" {
            if (-not $msvc -or -not $env:RDCU_W2KDDK) { return }
            $jobs += @{ Name = "contract_ntkit"; Exe = (Join-Path $msvc "VC98\BIN\CL.EXE")
                Path = "$msvc\VC98\BIN;$msvc\Common\MSDev98\Bin"
                Args = $NtFlags + @("-I$Inc", "-I$($env:RDCU_W2KDDK)\inc\ddk", "-I$($env:RDCU_W2KDDK)\inc",
                    "-I$msvc\VC98\INCLUDE")
                Obj = { param($o) "-Fo$o" }; Src = $KitUnit }
            $jobs += @{ Name = "fakehost_ntkit"; Exe = (Join-Path $msvc "VC98\BIN\CL.EXE")
                Path = "$msvc\VC98\BIN;$msvc\Common\MSDev98\Bin"
                Args = $NtFlags + @("-I$Inc", "-I$FakeInc", "-I$($env:RDCU_W2KDDK)\inc\ddk", "-I$($env:RDCU_W2KDDK)\inc",
                    "-I$msvc\VC98\INCLUDE")
                Obj = { param($o) "-Fo$o" }; Src = $FakeKitUnit }
        }
    }
    return $jobs
}

$bad = $false
$rows = @()
foreach ($k in $Kit) {
    $jobs = @(Get-Jobs $k)
    if ($jobs.Count -eq 0 -or -not (Test-Path -LiteralPath $jobs[0].Exe)) {
        Write-Host "kit $k`: not found (its environment variables, above)"
        $rows += "{0,-6} {1,-30} {2}" -f $k, "-", "NOT FOUND"
        $bad = $true
        continue
    }
    $dir = Join-Path $Out $k
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    $oldPath = $env:PATH
    $oldInc = $env:INCLUDE
    $oldLib = $env:LIB
    try {
        foreach ($j in $jobs) {
            $env:PATH = "$($j.Path);$oldPath"
            $env:INCLUDE = ""
            $env:LIB = ""
            $obj = Join-Path $dir "$($j.Name).obj"
            $log = Join-Path $dir "$($j.Name).log"
            if (Test-Path -LiteralPath $obj) { Remove-Item -LiteralPath $obj }
            $argv = $j.Args + @((& $j.Obj $obj), $j.Src)
            $ErrorActionPreference = "Continue"
            & $j.Exe @argv *> $log
            $rc = $LASTEXITCODE
            $ErrorActionPreference = "Stop"
            $text = @(Get-Content -LiteralPath $log)
            $warn = @($text | Where-Object { $_ -match "warning|Warning!|error|Error!" })
            if ($rc -ne 0 -or -not (Test-Path -LiteralPath $obj) -or $warn.Count -gt 0) {
                $state = "FAILED"
                $bad = $true
                Write-Host "== $k $($j.Name) FAILED"
                $warn | Select-Object -First 15 | ForEach-Object { Write-Host "   $_" }
            } else {
                $state = "ok"
            }
            $rows += "{0,-6} {1,-30} {2}" -f $k, $j.Name, $state
        }
    } finally {
        $env:PATH = $oldPath
        $env:INCLUDE = $oldInc
        $env:LIB = $oldLib
    }
}

Write-Host ""
$rows | ForEach-Object { Write-Host $_ }
if ($bad) { exit 1 }
exit 0
