# build-usb.ps1 - the per-unit compiles of design record 0008, section 7,
# steps 2 and 3: each file of WINUSB 1.4's code under src/ (and the compile
# checks in tests/compile: usbhsvc.h's form on the host contract, record
# 0056, the two of the base types, record 0026, and the one of src/usb4's
# header cm_rirqw.h, record 0051; the connection manager's tiers A and P in
# src/usb4 since record 0051, step 2, and its adapter, step 6; the xHCI
# core's files moved into src/xhci, record 0048, steps 3 to 5, and its
# adapter to the contract, record 0061) compiled on its own, with each
# toolchain the cores must build on, then linked by the three link checks
# below:
#
#   nt4    MSVC 6.0 with the NT 4.0 DDK (the NT 3.1 to 4.0 driver's kit)
#   w2k    MSVC 6.0 with the Windows 2000 DDK
#   wdk71  WDK 7.1's amd64 compiler
#   ow     Open Watcom 2's wcc386
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build-usb.ps1
#       [-Kit nt4,w2k,wdk71,ow] [-Out <dir>]
#
# Kits by environment variable (no default path; a kit not given is
# reported not found and its column skipped):
#   RDCU_MSVC6    MSVC 6.0's root (VC98, Common)
#   RDCU_NT4DDK   the NT 4.0 DDK's ddk folder (inc)
#   RDCU_W2KDDK   the Windows 2000 DDK's root (inc\ddk, inc)
#   RDCU_WDK71    WDK 7.1's root (bin\x86\amd64, inc\ddk, inc\api, inc\crt)
#   WATCOM        Open Watcom 2's root (binnt64 or binnt, h)
#
# The x86 MSVC flags are the NT 4.0 DDK's free build's, as rdc-usb-windows
# records them (docs/testing/nt31-msvc6-nt4ddk-load.md), without -WX so that
# warnings are counted, not fatal. The files under src/ include no kit
# header; only tests\compile\types_ntkit.c includes ntddk.h, which checks
# the base types (rdcutypes.h) and usbnt.h as an NT host file meets them.
# Since the interim seam's end (design record 0056, step 11) every unit has
# its one form, on the host contract. A unit compiled for the kits' C headers (stdarg.h) only
# reaches them through the kit's include path.
#
# Objects and logs go to -Out (default out\usb, git-ignored). The table at
# the end gives, per unit and kit, "ok", "ok, N warnings" or "FAILED"; each
# log is kept beside its object. The MSVC kits also write each unit's
# assembly listing beside its object (-FAs, name.asm), which
# scripts\sizes.py reads for the stack (roadmap task 6.3); a listing changes
# nothing the compiler generates. Exit 0 when every unit compiled with every
# kit found; 1 otherwise.

[CmdletBinding()]
param(
    [ValidateSet("nt4", "w2k", "wdk71", "ow")]
    [string[]]$Kit = @("nt4", "w2k", "wdk71", "ow"),
    [string]$Out = ""
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version 2.0
$Root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot "..")).Path
# Kits: a variable that is set wins; else the kit linked into tools\ (docs\build-and-test.md).
if (-not $env:RDCU_MSVC6) { foreach ($kitName in @("MSVC600", "msvc6")) { $kitDir = Join-Path $Root "tools\$kitName"; if (Test-Path -LiteralPath (Join-Path $kitDir "VC98\BIN\CL.EXE")) { $env:RDCU_MSVC6 = $kitDir; break } } }
if (-not $env:WATCOM) { $kitDir = Join-Path $Root "tools\watcom"; if (Test-Path -LiteralPath $kitDir) { $env:WATCOM = $kitDir } }
if (-not $env:RDCU_NT4DDK) { $kitDir = Join-Path $Root "tools\nt4ddk"; if (Test-Path -LiteralPath (Join-Path $kitDir "inc")) { $env:RDCU_NT4DDK = $kitDir } }
if (-not $env:RDCU_W2KDDK) { $kitDir = Join-Path $Root "tools\ntddk"; if (Test-Path -LiteralPath (Join-Path $kitDir "inc\ddk")) { $env:RDCU_W2KDDK = $kitDir } }
if (-not $env:RDCU_WDK71) { $kitDir = Join-Path $Root "tools\WinDDK71"; if (Test-Path -LiteralPath (Join-Path $kitDir "bin\x86\amd64\cl.exe")) { $env:RDCU_WDK71 = $kitDir } }
if ($Out -eq "") { $Out = Join-Path $Root "out\usb" }

$Units = @(
    "src\common\dmapool.c",
    "src\common\usbutil.c",
    "src\common\usbhub.c",
    "src\common\usbxfer.c",
    "src\common\usbclass.c",
    "src\common\usbenum.c",
    "src\common\usbsched.c",
    "src\common\rdcukept.c",
    "src\common\usblogx.c",
    # the export's pure helpers, which usblogx.c and the cores' parts call
    # (design record 0060, step 2a)
    "src\common\usblogw.c",
    # the front of several cores (design record 0056, step 5a)
    "src\common\rdcufront.c",
    # the shared layer's part of the contract's entries (record 0056, step
    # 5b)
    "src\common\rdcuctl.c",
    # the device layer (record 0056, step 7)
    "src\common\rdcudev.c",
    # the isochronous slice's pure part (record 0063, step 1)
    "src\common\rdcuiso.c",
    "src\common\rdcupsw.c",
    "src\common\rdcuclock.c",
    "src\common\rdcuhcwin.c",
    # the shared layer's part of it on the frame axis (record 0063, step 2)
    "src\common\usbiso.c",
    "src\uhci\hcuhci.c",
    "src\ohci\hcohci.c",
    "src\ehci\hcehci.c",
    "src\usb4\cm_dsd.c",
    "src\usb4\cm_live.c",
    "src\usb4\cm_netr.c",
    "src\usb4\cm_osc.c",
    "src\usb4\cm_oscc.c",
    "src\usb4\cm_oscs.c",
    "src\usb4\cm_rirq.c",
    "src\usb4\cm_status.c",
    "src\usb4\cm_vals.c",
    "src\usb4\net_frame.c",
    "src\usb4\rdcupcihp.c",
    "src\usb4\rdcutbt.c",
    "src\usb4\rdcutbv.c",
    "src\usb4\tbt_brnum.c",
    "src\usb4\tbt_chain.c",
    "src\usb4\tbt_hw.c",
    "src\usb4\tbt_icm.c",
    "src\usb4\tbt_pcihp.c",
    "src\usb4\tbt_ring.c",
    "src\usb4\tbt_topo.c",
    "src\usb4\tbt_u4cm.c",
    "src\usb4\tbt_xdp.c",
    "src\xhci\xhci_bot.c",
    "src\xhci\xhci_botctl.c",
    "src\xhci\xhci_caps.c",
    "src\xhci\xhci_cntrace.c",
    "src\xhci\xhci_ctx.c",
    "src\xhci\xhci_dbg.c",
    "src\xhci\xhci_desc.c",
    "src\xhci\xhci_devcall.c",
    "src\xhci\xhci_enum.c",
    # the frame axis's lap guard (design record 0063, step 2x)
    "src\xhci\xhci_frameax.c",
    "src\xhci\xhci_func.c",
    "src\xhci\xhci_hub.c",
    "src\xhci\xhci_inj.c",
    "src\xhci\xhci_testctl.c",
    "src\xhci\xhci_link.c",
    "src\xhci\xhci_log.c",
    # the xHCI core's part of the log's export (design record 0060, step 2b)
    "src\xhci\xhci_logx.c",
    "src\xhci\xhci_mem.c",
    "src\xhci\xhci_own.c",
    "src\xhci\xhci_pipe.c",
    "src\xhci\xhci_pirq.c",
    "src\xhci\xhci_poll.c",
    "src\xhci\xhci_msg4.c",
    "src\xhci\xhci_msg4ctl.c",
    "src\xhci\xhci_port.c",
    "src\xhci\xhci_psw.c",
    "src\xhci\xhci_quirk.c",
    "src\xhci\xhci_retry.c",
    "src\xhci\xhci_retryctl.c",
    "src\xhci\xhci_retryburst.c",
    "src\xhci\xhci_retryentry.c",
    "src\xhci\xhci_ring.c",
    "src\xhci\xhci_snap.c",
    "src\xhci\xhci_sshub.c",
    "src\xhci\xhci_stage.c",
    "src\xhci\xhci_stream.c",
    "src\xhci\xhci_strict.c",
    "src\xhci\xhci_strictchk.c",
    "src\xhci\xhci_susp.c",
    "src\xhci\xhci_tol.c",
    "src\xhci\xhci_topo.c",
    "src\xhci\xhci_whyrec.c",
    "src\xhci\xhci_xfer.c",
    "src\xhci\xhci_xpipe.c",
    "src\xhci\xhci_xport.c",
    "src\xhci\xhci_xstat.c",
    "src\xhci\xhci_cmd.c",
    "src\xhci\xhci_cmdtimer.c",
    "src\xhci\xhci_cfgctl.c",
    "src\xhci\xhci_cfgqueue.c",
    "src\xhci\xhci_core.c",
    "src\xhci\xhci_ctl.c",
    "src\xhci\xhci_ctltimers.c",
    "src\xhci\xhci_devev.c",
    "src\xhci\xhci_enumctl.c",
    "src\xhci\xhci_evt.c",
    "src\xhci\xhci_hubctl.c",
    "src\xhci\xhci_init.c",
    "src\xhci\xhci_pci.c",
    "src\xhci\xhci_poller.c",
    "src\xhci\xhci_tickctl.c",
    "src\xhci\xhci_quirkctl.c",
    "src\xhci\xhci_counters.c",
    "src\xhci\xhci_reset.c",
    "src\xhci\xhci_sshubctl.c",
    "src\xhci\xhci_staging.c",
    "src\xhci\xhci_stagecontract.c",
    "src\xhci\xhci_suspedge.c",
    "src\xhci\xhci_suspctl.c",
    "src\xhci\xhci_timers.c",
    "src\xhci\xhci_xferio.c",
    "src\xhci\xhci_pages.c",
    # the xHCI core's adapter to the contract (design record 0061): compiled
    # with the rest, linked only by the third link below, never the first
    "src\xhci\xhci_adapt.c",
    "src\xhci\xhci_adapt_dev.c",
    "src\xhci\xhci_adapt_off.c",
    "tests\compile\hsvc_contract.c",
    "tests\compile\types_alone.c",
    "tests\compile\types_ntkit.c",
    "tests\compile\usb4_alone.c",
    "tests\compile\xhci_alone.c"
)
# Units compiled in Open Watcom's strict mode: its own keyword `interrupt`
# is a name in them (RDCUQUAL's makefile compiles the same file so).
$OwStrict = @("src\xhci\xhci_pirq.c")
$NtKitOnly = @("tests\compile\types_ntkit.c")
$Inc = Join-Path $Root "src\include"
# src\usb4 after src\include, for its header's compile check
# (tests\compile\usb4_alone.c, design record 0051, step 1).
$IncUsb4 = Join-Path $Root "src\usb4"
# src\xhci after it, for the compile check of its headers
# (tests\compile\xhci_alone.c, design record 0048, step 3).
$IncXhci = Join-Path $Root "src\xhci"
# src\common last: a controller's file may include a header of it (design
# record 0048, section 7), as src\xhci's do rdcukept.h.
$IncCommon = Join-Path $Root "src\common"

$X86Flags = @("-nologo", "-c", "-W3", "-Gz", "-Zp8", "-Gy", "-Oxs", "-Oy", "-GF", "-Zl", "-GX-",
    "-D_X86_=1", "-Di386=1", "-DSTD_CALL", "-DCONDITION_HANDLING=1", "-DNT_UP=1", "-DNT_INST=0",
    "-DWIN32=100", "-D_NT1X_=100", "-DWINNT=1", "-D_WIN32_WINNT=0x0400", "-DDEVL=1", "-DFPO=1",
    "-DNDEBUG")

function Get-Kit([string]$Name) {
    $msvc = $env:RDCU_MSVC6
    switch ($Name) {
        "nt4" {
            if (-not $msvc -or -not $env:RDCU_NT4DDK) { return $null }
            return @{ Exe = (Join-Path $msvc "VC98\BIN\CL.EXE")
                Path = "$msvc\VC98\BIN;$msvc\Common\MSDev98\Bin"
                Args = $X86Flags + @("-I$Inc", "-I$IncUsb4", "-I$IncXhci", "-I$IncCommon", "-I$($env:RDCU_NT4DDK)\inc", "-I$msvc\VC98\INCLUDE")
                Obj = { param($o) "-Fo$o" } }
        }
        "w2k" {
            if (-not $msvc -or -not $env:RDCU_W2KDDK) { return $null }
            return @{ Exe = (Join-Path $msvc "VC98\BIN\CL.EXE")
                Path = "$msvc\VC98\BIN;$msvc\Common\MSDev98\Bin"
                Args = $X86Flags + @("-I$Inc", "-I$IncUsb4", "-I$IncXhci", "-I$IncCommon", "-I$($env:RDCU_W2KDDK)\inc\ddk", "-I$($env:RDCU_W2KDDK)\inc",
                    "-I$msvc\VC98\INCLUDE")
                Obj = { param($o) "-Fo$o" } }
        }
        "wdk71" {
            if (-not $env:RDCU_WDK71) { return $null }
            $w = $env:RDCU_WDK71
            return @{ Exe = (Join-Path $w "bin\x86\amd64\cl.exe")
                Path = "$w\bin\x86\amd64;$w\bin\x86"
                Args = @("-nologo", "-c", "-W3", "-Zl", "-GS-", "-D_AMD64_", "-D_WIN64", "-DNDEBUG",
                    "-I$Inc", "-I$IncUsb4", "-I$IncXhci", "-I$IncCommon", "-I$w\inc\ddk", "-I$w\inc\api", "-I$w\inc\crt")
                Obj = { param($o) "-Fo$o" } }
        }
        "ow" {
            if (-not $env:WATCOM) { return $null }
            $bin = Join-Path $env:WATCOM "binnt64"
            if (-not (Test-Path -LiteralPath (Join-Path $bin "wcc386.exe"))) { $bin = Join-Path $env:WATCOM "binnt" }
            return @{ Exe = (Join-Path $bin "wcc386.exe")
                Path = $bin
                Args = @("-zq", "-w3", "-bt=nt", "-zl", "-s", "-ox", "-I=$Inc", "-I=$IncUsb4", "-I=$IncXhci", "-I=$IncCommon", "-I=$($env:WATCOM)\h")
                Obj = { param($o) "-fo=$o" } }
        }
    }
}

# The first link (record 0008, section 7, step 6): every object of a file
# under src\ linked into one image with no entry point and no library, so
# that every name it leaves unresolved is listed by the linker. Stubbing
# nothing, the expected list is the host contract's services
# (src\include\rdcuhost.h, its RdcuSvc names), the image's list of cores
# RdcuCoreList, which src\common\rdcufront.c reads and a host's image
# defines (src\include\rdcucore.h), and the names the xHCI core still asks
# its host for through its own interim seam, listed one by one in
# scripts\rules\xhci-host-names.txt (design record 0048, question 294), and
# nothing else: a name outside them means something excluded is still
# reached. A name listed there that the link no longer leaves unresolved is
# a fault too, so the list shrinks with that seam. Since design record
# 0056's step 11 no unit has a form on record 0008's interim seam, and none
# of its Os* services is a name the link may leave.
$ContractNames = @(Select-String -LiteralPath (Join-Path $Inc "rdcuhost.h") -Pattern '\b(RdcuSvc[A-Za-z0-9]+)\s*\(' -AllMatches |
    ForEach-Object { $_.Matches } | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique)
# The first link omits the contract adapter, which supplies these entries
# to the configuration queue. The third link holds them to that definition.
$CfgAdapterNames = @("RdcuXhciBotSlowEnd", "RdcuXhciCore", "RdcuXhciDev",
    "RdcuXhciDevUsbd", "RdcuXhciPipe", "RdcuXhciPipeHandle",
    "XhciAdaptDevSelectAltSource")
$CoreNames = @($ContractNames + @("RdcuCoreList") + $CfgAdapterNames)

$XhciHostNames = @(Get-Content -LiteralPath (Join-Path $PSScriptRoot "rules\xhci-host-names.txt") |
    ForEach-Object { ($_ -replace '#.*$', '').Trim() } | Where-Object { $_ -ne "" })

# The second link, of usbhsvc.h's check alone (tests\compile\
# hsvc_contract.c, design record 0056, step 1): every name it leaves
# unresolved is a service of rdcuhost.h, and there is one at least, so that
# a link that did not look is no pass.

# The third link, the xHCI core on the contract (design record 0061, section
# 7, step 5): every object of src\xhci, the adapter's three units among them,
# with the units of src\common the core and the front call, and the image's
# list (tests\compile\xhci_image.c, RdcuCoreList with RdcuCoreXhci), no
# entry and no library. Every name it leaves unresolved is a service of
# rdcuhost.h, none is a name of xhci-host-names.txt, and there is one at
# least. Since the interim seam's end every unit has its one form, so the
# units of src\common are the first link's objects; the image's list alone
# is compiled into the kit's folder ct.
$AdaptUnits = @("src\xhci\xhci_adapt.c", "src\xhci\xhci_adapt_dev.c", "src\xhci\xhci_adapt_off.c", "src\xhci\xhci_retryentry.c", "src\xhci\xhci_stagecontract.c")
$XhciCommonUnits = @("src\common\rdcufront.c", "src\common\rdcukept.c", "src\common\usblogw.c",
    "src\common\usblogx.c", "src\common\rdcupsw.c")
$XhciCtUnits = @("tests\compile\xhci_image.c")

function Invoke-CoreLink([string]$K, $Tc, [string]$Dir, [string[]]$Sources, [string]$Image, [string[]]$Allowed, [string[]]$HostNames, [string[]]$MoreObjs = @()) {
    # A linker's messages on standard error are its result, not a failure here.
    $ErrorActionPreference = "Continue"
    $objs = @($Sources |
        ForEach-Object { Join-Path $Dir ([IO.Path]::GetFileNameWithoutExtension($_) + ".obj") }) + @($MoreObjs)
    $img = Join-Path $Dir "$Image.dll"
    $log = Join-Path $Dir "$Image.link.log"
    if ($K -eq "ow") {
        $wl = Join-Path (Split-Path $Tc.Exe) "wlink.exe"
        $argv = @("option", "quiet", "system", "nt_dll", "name", $img, "file", ($objs -join ","))
        & $wl @argv *> $log
        $pat = 'Error! E2028: (\S+) is an undefined reference'
    } else {
        $ln = Join-Path (Split-Path $Tc.Exe) "link.exe"
        $mach = if ($K -eq "wdk71") { "-machine:amd64" } else { "-machine:i386" }
        $argv = @("-nologo", "-dll", "-noentry", "-nodefaultlib", $mach, "-out:$img") + $objs
        & $ln @argv *> $log
        $pat = 'unresolved external symbol (\S+)'
    }
    $text = Get-Content -LiteralPath $log
    $raw = @($text | ForEach-Object { if ($_ -match $pat) { $Matches[1] } } | Sort-Object -Unique)
    # Undecorate: MSVC x86 _Name@n (stdcall) or _Name (cdecl); OW Name_; amd64 Name.
    $names = @($raw | ForEach-Object { ($_ -replace '^_', '' -replace '@\d+$', '' -replace '_$', '') } | Sort-Object -Unique)
    $outside = @($names | Where-Object { $Allowed -cnotcontains $_ -and $HostNames -cnotcontains $_ })
    $stale = @($HostNames | Where-Object { $names -cnotcontains $_ })
    # Open Watcom's linker reports a name defined twice as a warning (W1027,
    # the second definition ignored); it is a fault of the image all the same.
    $other = @($text | Where-Object { $_ -match '(error LNK\d+|Error! E\d+|Warning! W1027)' -and $_ -notmatch $pat -and $_ -notmatch 'LNK1120|E2028|unresolved externals' })
    $hostNamed = @($names | Where-Object { $HostNames -ccontains $_ })
    $summary = "{0} unresolved, {1} of them the xHCI core's host names, {2} outside the contract" -f $names.Count, $hostNamed.Count, $outside.Count
    if ($other.Count -gt 0) { $summary += "; other link errors: " + ($other -join " | ") }
    return @{ Unresolved = $names; Outside = $outside; Stale = $stale; Other = $other; Summary = $summary }
}

$linked = @{}
$contract = @{}
$xhciCt = @{}
$results = @{}
$failed = $false
$found = @()
foreach ($k in $Kit) {
    $tc = Get-Kit $k
    if ($null -eq $tc -or -not (Test-Path -LiteralPath $tc.Exe)) {
        Write-Host "kit $k`: not found (its environment variables, above)"
        continue
    }
    $found += $k
    $dir = Join-Path $Out $k
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    $oldPath = $env:PATH
    $env:PATH = "$($tc.Path);$oldPath"
    $env:INCLUDE = ""
    $env:LIB = ""
    try {
        foreach ($u in $Units) {
            if ($k -eq "ow" -and $NtKitOnly -contains $u) { $results["$u|$k"] = "n/a (no NT kit)"; continue }
            $name = [IO.Path]::GetFileNameWithoutExtension($u)
            $obj = Join-Path $dir "$name.obj"
            $log = Join-Path $dir "$name.log"
            $argv = $tc.Args + @((& $tc.Obj $obj), (Join-Path $Root $u))
            if ($k -eq "ow" -and $OwStrict -contains $u) { $argv = @("-za") + $argv }
            if ($k -ne "ow") { $argv = @("-FAs", "-Fa$(Join-Path $dir "$name.asm")") + $argv }
            # A compiler's messages on standard error are its result, not a
            # failure here (Open Watcom writes its warnings there).
            $ErrorActionPreference = "Continue"
            & $tc.Exe @argv *> $log
            $rc = $LASTEXITCODE
            $ErrorActionPreference = "Stop"
            $text = Get-Content -LiteralPath $log
            $warn = @($text | Where-Object { $_ -match "warning" }).Count
            if ($rc -ne 0 -or -not (Test-Path -LiteralPath $obj)) {
                $results["$u|$k"] = "FAILED"
                $failed = $true
                Write-Host "== $u ($k) FAILED"
                $text | Where-Object { $_ -match "error|warning" } | Select-Object -First 10 | ForEach-Object { Write-Host "   $_" }
            } elseif ($warn -gt 0) {
                $results["$u|$k"] = "ok, $warn warnings"
                Write-Host "== $u ($k) warnings:"
                $text | Where-Object { $_ -match "warning" } | ForEach-Object { Write-Host "   $_" }
            } else {
                $results["$u|$k"] = "ok"
            }
        }
        # The third link's image list, into the kit's folder ct.
        $ctDir = Join-Path $dir "ct"
        New-Item -ItemType Directory -Force -Path $ctDir | Out-Null
        $ctObjs = @()
        foreach ($u in $XhciCtUnits) {
            $name = [IO.Path]::GetFileNameWithoutExtension($u)
            $obj = Join-Path $ctDir "$name.obj"
            $log = Join-Path $ctDir "$name.log"
            $argv = $tc.Args + @((& $tc.Obj $obj), (Join-Path $Root $u))
            $ErrorActionPreference = "Continue"
            & $tc.Exe @argv *> $log
            $rc = $LASTEXITCODE
            $ErrorActionPreference = "Stop"
            $text = Get-Content -LiteralPath $log
            $warn = @($text | Where-Object { $_ -match "warning" }).Count
            if ($rc -ne 0 -or -not (Test-Path -LiteralPath $obj)) {
                $results["$u (contract)|$k"] = "FAILED"
                $failed = $true
                Write-Host "== $u ($k) FAILED"
                $text | Where-Object { $_ -match "error|warning" } | Select-Object -First 10 | ForEach-Object { Write-Host "   $_" }
            } elseif ($warn -gt 0) {
                $results["$u (contract)|$k"] = "ok, $warn warnings"
                Write-Host "== $u ($k) warnings:"
                $text | Where-Object { $_ -match "warning" } | ForEach-Object { Write-Host "   $_" }
            } else {
                $results["$u (contract)|$k"] = "ok"
            }
            $ctObjs += $obj
        }
        $linked[$k] = Invoke-CoreLink $k $tc $dir @($Units | Where-Object { $_ -like "src\*" -and $AdaptUnits -notcontains $_ }) "usbcore" $CoreNames $XhciHostNames
        $contract[$k] = Invoke-CoreLink $k $tc $dir @("tests\compile\hsvc_contract.c") "hsvc_contract" $ContractNames @()
        $xhciCt[$k] = Invoke-CoreLink $k $tc $dir @(@($Units | Where-Object { $_ -like "src\xhci\*" }) + $XhciCommonUnits) "xhci_contract" $ContractNames @() $ctObjs
    } finally {
        $env:PATH = $oldPath
    }
}

Write-Host ""
Write-Host "link of the objects under src\ (no entry, no library, nothing stubbed):"
foreach ($k in $found) {
    $r = $linked[$k]
    Write-Host ("  {0,-6} {1}" -f $k, $r.Summary)
    # A link error other than an unresolved name (a name defined twice, a
    # bad object) fails the check, whatever the names left.
    if ($r.Other.Count -gt 0) { $failed = $true }
    if ($r.Unresolved.Count -gt 0) { Write-Host ("         unresolved: " + ($r.Unresolved -join " ")) }
    if ($r.Outside.Count -gt 0) {
        Write-Host ("         OUTSIDE THE CONTRACT: " + ($r.Outside -join " "))
        $failed = $true
    }
    if ($r.Stale.Count -gt 0) {
        Write-Host ("         LISTED IN xhci-host-names.txt AND NOT ASKED: " + ($r.Stale -join " "))
        $failed = $true
    }
}

Write-Host ""
Write-Host "link of usbhsvc.h's check alone (tests\compile\hsvc_contract.c):"
foreach ($k in $found) {
    $r = $contract[$k]
    Write-Host ("  {0,-6} {1}" -f $k, $r.Summary)
    if ($r.Other.Count -gt 0) { $failed = $true }
    if ($r.Outside.Count -gt 0) {
        Write-Host ("         OUTSIDE THE CONTRACT: " + ($r.Outside -join " "))
        $failed = $true
    }
    if ($r.Unresolved.Count -eq 0) {
        Write-Host "         NOT READ: the link named no service"
        $failed = $true
    }
}

Write-Host ""
Write-Host "link of the xHCI core on the contract (src\xhci with its adapter, tests\compile\xhci_image.c):"
foreach ($k in $found) {
    $r = $xhciCt[$k]
    Write-Host ("  {0,-6} {1}" -f $k, $r.Summary)
    if ($r.Other.Count -gt 0) { $failed = $true }
    if ($r.Outside.Count -gt 0) {
        Write-Host ("         OUTSIDE THE CONTRACT: " + ($r.Outside -join " "))
        $failed = $true
    }
    if ($r.Unresolved.Count -eq 0) {
        Write-Host "         NOT READ: the link named no service"
        $failed = $true
    }
}

Write-Host ""
Write-Host ("{0,-30}" -f "unit") -NoNewline
foreach ($k in $found) { Write-Host ("{0,-18}" -f $k) -NoNewline }
Write-Host ""
foreach ($u in $Units) {
    Write-Host ("{0,-30}" -f $u) -NoNewline
    foreach ($k in $found) { Write-Host ("{0,-18}" -f $results["$u|$k"]) -NoNewline }
    Write-Host ""
}
foreach ($u in $XhciCtUnits) {
    Write-Host ("{0,-30}" -f "$u (ct)")
    Write-Host ("{0,-30}" -f "") -NoNewline
    foreach ($k in $found) { Write-Host ("{0,-18}" -f $results["$u (contract)|$k"]) -NoNewline }
    Write-Host ""
}
if ($failed -or $found.Count -ne $Kit.Count) { exit 1 }
exit 0
