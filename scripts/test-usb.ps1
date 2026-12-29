# test-usb.ps1 - the host tests of design record 0008 built and run with the
# project's compilers on the build host (Windows), as console programs with
# each compiler's own C library (a host test is not driver code):
#
#   msvc6  MSVC 6.0 (RDCU_MSVC6), x86
#   ow     Open Watcom 2's wcl386 (WATCOM), x86
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\test-usb.ps1
#       [-Compiler msvc6,ow] [-Out <dir>] [-Rebuild] [-TestTimeout <seconds>]
#       [-WarningFixture]
#
# A build with a warning fails before the program is run or cached.
# -WarningFixture builds just the deliberately warning-producing fixture.
#
# A test whose inputs are unchanged is reused while a change is iterated on
# (scripts\testcache.ps1); a result that is recorded comes from -Rebuild or
# RDCU_REBUILD=1, which scripts\build.ps1 sets (docs\build-and-test.md,
# "Reuse of test programs").
#
# Each test program runs under a time limit, 120 seconds by default, set by
# -TestTimeout or RDCU_TEST_TIMEOUT (seconds; the parameter wins): a program
# still running at the limit is killed and reported as failed, "timed out",
# and the run goes on with the next test (docs\build-and-test.md, "Time limit
# of a test program").
#
# The tests: tests\host\test_format.c, the log formatter's %p at a
# pointer's width (src\common\usbutil.c), on the fake host of the host
# contract (tests\host\fakehost.c). The suites on the fake host of the
# interim seam (tests\host\fakeseam.c) went with the seam (design record
# 0056, step 11); the contract suites below hold the cores. WINUSB 1.4's
# tsyncrundown.py needs GCC, POSIX threads and the sanitizers and is run on
# Linux (tests\host\README.md). And the VxD helpers' tests (design record
# 0035, section 9): tests\host\test_vxd_pump.c, test_vxd_defer.c,
# test_vxd_vmm.c, test_vxd_heap.c, test_vxd_exec.c, test_vxd_clock.c,
# test_vxd_pci.c and test_vxd_log.c, each of which includes hostlib\vxd's
# sources on the fakes of tests\host\vxdfake, and test_vxd_switch.c; all nine
# link the real switch, hostlib\vxd\rdcvswt.asm, which NASM (RDCU_NASM, the path of
# nasm.exe) assembles first as -f win32 against the placeholder include of
# scripts\vxdh-services.py. And tests\host\test_fakehost.c, the self-test of
# the fake host of the host contract (tests\host\fakehost.c, design record
# 0006, roadmap task 1.5): each service in each context and state of the
# locks, accepted or refused as the contract has it. And
# tests\host\test_hsvc.c, the contract form of src\include\usbhsvc.h with
# two controllers on that fake host (design record 0056, section 9). And
# xHCI98's 36 suites of the xHCI core (roadmap task 4.9), tests\xhci98's
# test_membuf to test_own, each over the files of src\xhci that
# tests\xhci98\run-host-tests.cmd links with it, with XHCI_HOST_TEST
# And xHCI98's suites of
# the connection manager's
# tiers A and P (roadmap task 5.5): tests\xhci98's test_cm,
# test_tbt_*, test_cm_osc, test_cm_live, test_cm_dsd, test_cm_rirq,
# test_cm_net, test_net_frame and, over the fake fabric u4_fakefab.c,
# test_u4cm, test_u4v2 and test_u4xd, each with XHCI_HOST_TEST; and the
# tier B pieces of design record 0064: test_cm_status, the status record's
# builder, and test_cm_oscs, the known-board route's SMBIOS half, built a
# second time as test_cm_oscs_rel with CM_OSCP_RELEASE. And the
# connection manager's adapter (design record 0051, section 8):
# tests\host\test_tbt_adapt.c on the fake host of the host contract, and
# tests\host\test_tbt_park.c on the VxD helpers' executor and its switch,
# each of which includes src\usb4\rdcutbt.c over the same fake fabric and
# links the view's rdcutbv.c and cm_status.c (record 0064). The xHCI
# tests (those suites, test_xhci_timers and test_xhci_dmakeep) are built
# with src\xhci and src\usb4 on the include path, then src\include and
# src\common (design record 0048, sections 7 and 8): a suite includes the
# files it tests by bare name. Exit 0 when every test built and passed with
# every compiler found; 1 otherwise.

[CmdletBinding()]
param(
    [ValidateSet("msvc6", "ow")]
    [string[]]$Compiler = @("msvc6", "ow"),
    [string]$Out = "",
    [switch]$Rebuild,
    [string]$TestTimeout = "",
    [string[]]$Suite = @(),
    # The DOS inventory check uses all four kits unless a targeted run selects fewer.
    [ValidateSet("nt4", "w2k", "wdk71", "ow")]
    [string[]]$DosKit = @("nt4", "w2k", "wdk71", "ow"),
    [switch]$WarningFixture
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version 2.0
$Root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot "..")).Path
. (Join-Path $PSScriptRoot "host-test-manifest.ps1")
# Kits: a variable that is set wins; else the kit linked into tools\ (docs\build-and-test.md).
if (-not $env:RDCU_MSVC6) { foreach ($kitName in @("MSVC600", "msvc6")) { $kitDir = Join-Path $Root "tools\$kitName"; if (Test-Path -LiteralPath (Join-Path $kitDir "VC98\BIN\CL.EXE")) { $env:RDCU_MSVC6 = $kitDir; break } } }
if (-not $env:WATCOM) { $kitDir = Join-Path $Root "tools\watcom"; if (Test-Path -LiteralPath $kitDir) { $env:WATCOM = $kitDir } }
if (-not $env:RDCU_NASM) { $kitDir = Join-Path $Root "tools\nasm\nasm.exe"; if (Test-Path -LiteralPath $kitDir) { $env:RDCU_NASM = $kitDir } }
. (Join-Path $PSScriptRoot "testcache.ps1")
if ($Out -eq "") {
    $Out = Join-Path $Root $(if ($WarningFixture) { "out\usb-test-warning" } else { "out\usb-test" })
}
$Out = Get-TestImagePath $Out

# The time limit of one test program: the parameter, else RDCU_TEST_TIMEOUT,
# else 120 seconds. Only a whole number of seconds from 1 to 2147483 (the
# millisecond wait must fit an int) is accepted; anything else, 0 and a
# fraction included, is refused before any program runs.
$TimeoutText = "120"
$TimeoutFrom = "the default"
if ($TestTimeout -ne "") { $TimeoutText = $TestTimeout; $TimeoutFrom = "-TestTimeout" }
elseif ($env:RDCU_TEST_TIMEOUT) { $TimeoutText = $env:RDCU_TEST_TIMEOUT; $TimeoutFrom = "RDCU_TEST_TIMEOUT" }
if ($TimeoutText -notmatch '^[0-9]{1,7}\z' -or [int]$TimeoutText -lt 1 -or [int]$TimeoutText -gt 2147483) {
    Write-Host "FAIL $TimeoutFrom must be a whole number of seconds from 1 to 2147483"
    exit 1
}
$TestTimeout = [int]$TimeoutText

# Runs one test program and gives its output lines, its exit code and whether
# the limit ended it. The program's output is read on tasks, so a program that
# fills a pipe is not mistaken for one that hangs; one still running at the
# limit is killed with its children.
function Invoke-TestProgram([string]$Exe, [int]$Seconds) {
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    Assert-HostTestManifest $Exe
    $psi.FileName = $Exe
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.CreateNoWindow = $true
    $p = [System.Diagnostics.Process]::Start($psi)
    try {
        $so = $p.StandardOutput.ReadToEndAsync()
        $se = $p.StandardError.ReadToEndAsync()
        $timedOut = -not $p.WaitForExit($Seconds * 1000)
        if ($timedOut) {
            # taskkill's stderr must not throw under Stop and skip the rest
            $eap = $ErrorActionPreference
            $ErrorActionPreference = "Continue"
            try { & taskkill.exe /T /F /PID $p.Id *> $null } catch { }
            $ErrorActionPreference = $eap
            try { $p.Kill() } catch { }
            [void]$p.WaitForExit(10000)
        } else {
            $p.WaitForExit()
        }
        $lines = @()
        foreach ($task in @($so, $se)) {
            $text = ""
            if ($task.Wait(10000)) { $text = $task.Result }
            $part = @($text -split "\r?\n")
            if ($part.Count -gt 0 -and $part[-1] -eq "") { $part = @($part | Select-Object -SkipLast 1) }
            $lines += $part
        }
        $code = 1
        if (-not $timedOut) { $code = $p.ExitCode }
        return [pscustomobject]@{ Lines = $lines; Code = $code; TimedOut = $timedOut }
    } finally {
        $p.Dispose()
    }
}

# the log formatter's %p at a pointer's width (design record 0005, section
# 4), on the fake host of the host contract
$Tests = @{
    "test_format" = @("tests\host\test_format.c", "src\common\usbutil.c", "tests\host\fakehost.c",
        "src\common\usblogw.c")
}
# the log's text ring and export (design record 0037, step 1) in the
# contract build, with the controllers' sections of model cores (design
# record 0060, step 2a): the test includes src\common\usblogx.c and links
# the formatter for its feed, and the export's pure helpers,
# src\common\usblogw.c, with the schedule's src\common\usbsched.c and the
# isochronous slice's usbiso.c over rdcuiso.c (design records 0021 and
# 0063); RDCU_ON_CONTRACT below
$Tests["test_logx_ct"] = @("tests\host\test_logx_ct.c", "src\common\usbutil.c", "tests\host\fakehost.c",
    "src\common\usblogw.c", "src\common\usbsched.c", "src\common\usbiso.c", "src\common\rdcuiso.c")
# src\common\usbsched.c alone (design record 0021)
$Tests["test_sched"] = @("tests\host\test_sched.c", "src\common\usbsched.c")
# The xHCI core's logical timers (design record 0034), from src/xhci.
$Tests["test_xhci_timers"] = @("tests\host\test_xhci_timers.c", "src\xhci\xhci_timers.c")
# The xHCI core's DMA retention (design record 0034, step 5): the test
# includes staging's file and the pure half it calls, the rest of staging's
# calls stubbed.
$Tests["test_xhci_dmakeep"] = @("tests\host\test_xhci_dmakeep.c", "src\xhci\xhci_ring.c")
# The xHCI core's poller (design record 0034, step 4): the test includes
# src\xhci\xhci_poller.c and links its pure half and the timer table.
$Tests["test_xhci_msg4"] = @("tests\host\test_xhci_msg4.c", "src\xhci\xhci_msg4.c")
$Tests["test_xhci_msg4ctl"] = @("tests\host\test_xhci_msg4ctl.c", "src\xhci\xhci_msg4ctl.c", "src\xhci\xhci_msg4.c")
$Tests["test_xhci_tickctl"] = @("tests\host\test_xhci_tickctl.c", "src\xhci\xhci_poll.c")
$Tests["test_xhci_poller"] = @("tests\host\test_xhci_poller.c", "src\xhci\xhci_poll.c", "src\xhci\xhci_timers.c")
# The xHCI core's page-list conversion (design record 0058, step 1): the
# test includes src\xhci\xhci_pages.c and links xhci_xpipe.c, whose
# XhciXpipeAppendRun the channel routine's fallback calls.
$Tests["test_xhci_pages"] = @("tests\host\test_xhci_pages.c", "src\xhci\xhci_xpipe.c")
# The xHCI core's adapter to the host contract (design record 0061, steps 1
# to 3), on the fake host through the front, with the core's own state, its
# pipe engine, its start, stop and hold, its timer table, the pure units
# they call and record 0038's helper; the controller sequence the lifecycle
# reaches is xadapt_life.c's fakes, the rest of their calls xadapt_rest.c's
# stubs.
$Tests["test_xhci_adapt"] = @("tests\host\test_xhci_adapt.c", "tests\host\fakehost.c", "src\common\rdcufront.c",
    "src\xhci\xhci_core.c", "src\xhci\xhci_botctl.c", "src\xhci\xhci_counters.c", "src\xhci\xhci_xstat.c", "src\xhci\xhci_xferio.c", "src\xhci\xhci_ctl.c", "src\xhci\xhci_tickctl.c",
    "src\xhci\xhci_msg4ctl.c", "src\xhci\xhci_msg4.c",
    "src\xhci\xhci_pipe.c", "src\xhci\xhci_xpipe.c", "src\xhci\xhci_pages.c", "src\xhci\xhci_tol.c",
    "src\xhci\xhci_timers.c", "src\xhci\xhci_poll.c", "src\common\rdcukept.c", "tests\host\xadapt_rest.c",
    "tests\host\xadapt_life.c", "src\common\rdcupsw.c", "src\xhci\xhci_retryburst.c", "src\xhci\xhci_retry.c",
    "src\xhci\xhci_stagecontract.c", "src\xhci\xhci_suspctl.c")
# The state record 0050's pair 1 moves into the xHCI core's own state:
# the test includes src\xhci\xhci_core.c, with the hubs' records, the
# scratch and the two deadlines, on a modelled clock.
$Tests["test_xhci_corestate"] = @("tests\host\test_xhci_corestate.c")
# The command and endpoint 0 layer record 0050's pair 2 moves into the
# xHCI core: the test includes src\xhci\xhci_enumctl.c and links the
# deadlines, the TRB builders and ring, the busy step, the tolerance rules
# and the waiter's bound. Restore uses the real link and PORTSC rules with
# scripted register observations. Unexercised enumeration calls live in
# ep0ctl_rest.c, each counting a stray call.
$Tests["test_xhci_waitbudget"] = @("tests\host\test_xhci_waitbudget.c", "src\xhci\xhci_core.c")
$Tests["test_xhci_ep0ctl"] = @("tests\host\test_xhci_ep0ctl.c", "src\xhci\xhci_core.c", "src\xhci\xhci_ring.c", "src\xhci\xhci_enum.c", "src\xhci\xhci_tol.c", "src\xhci\xhci_timers.c", "src\xhci\xhci_link.c", "src\xhci\xhci_port.c", "src\xhci\xhci_func.c", "tests\host\ep0ctl_rest.c")
# The rest of the enumeration record 0050's pair 4 moves into the xHCI core
# (the settle, the detach, the resume keep's flags, the presence word's
# readers, the atomics): the test includes src\xhci\xhci_enumctl.c and links
# the deadlines, the enumeration's pure rules and the tolerance; the calls
# it does not drive are counting stubs in enumctl_rest.c.
$Tests["test_xhci_enumctl"] = @("tests\host\test_xhci_enumctl.c", "src\xhci\xhci_core.c", "src\xhci\xhci_enum.c", "src\xhci\xhci_tol.c", "tests\host\enumctl_rest.c", "tests\host\configdma_fake.c", "src\xhci\xhci_timers.c")
# The configuration record 0050's pair 5 moves into the xHCI core (the
# selections' carrier XHCI_CFG_SELECT, the service's two parts, the cut
# edits): the test includes src\xhci\xhci_cfgctl.c and links the pipe rules,
# the switch's ownership steps and the tolerance; the calls it does not
# drive are counting stubs in cfgctl_rest.c.
$Tests["test_xhci_streamgrant"] = @("tests\host\test_xhci_streamgrant.c", "src\xhci\xhci_stream.c", "src\xhci\xhci_quirk.c")
$Tests["test_xhci_cfgctl"] = @("tests\host\test_xhci_cfgctl.c", "src\xhci\xhci_pipe.c", "src\xhci\xhci_own.c", "src\xhci\xhci_tol.c", "tests\host\cfgctl_rest.c")
$Tests["test_xhci_cfgqueue"] = @("tests\host\test_xhci_cfgqueue.c", "tests\host\cfgqueue_fake.c", "src\xhci\xhci_cfgqueue.c")
$Tests["test_xhci_cfgqueue_host"] = @("tests\host\test_xhci_cfgqueue_host.c", "tests\host\cfgqueue_fake.c", "src\xhci\xhci_cfgqueue.c")
# Regression tests of fixes xHCI98 made after field reports (its issues 2,
# 15, 24, 26 and 29), each driving the fix through the unit it includes
# (src\xhci\xhci_cfgctl.c, xhci_enumctl.c, xhci_cmd.c) on scripted controller
# answers; the calls each does not drive are counting stubs in its own
# x98_*_rest.c (docs\testing\x98-regressions.md).
$Tests["test_x98_cfgdeq"] = @("tests\host\test_x98_cfgdeq.c", "src\xhci\xhci_pipe.c", "src\xhci\xhci_own.c", "src\xhci\xhci_tol.c", "tests\host\x98_cfgdeq_rest.c")
$Tests["test_x98_cfgdeq_qemu"] = $Tests["test_x98_cfgdeq"]
$Tests["test_x98_resetorder"] = @("tests\host\test_x98_resetorder.c", "src\xhci\xhci_pipe.c", "src\xhci\xhci_own.c", "src\xhci\xhci_tol.c", "tests\host\x98_resetorder_rest.c")
$Tests["test_x98_enumport"] = @("tests\host\test_x98_enumport.c", "src\xhci\xhci_core.c", "src\xhci\xhci_enum.c", "src\xhci\xhci_tol.c", "tests\host\x98_enumport_rest.c", "tests\host\configdma_fake.c")
$Tests["test_x98_speedroot"] = @("tests\host\test_x98_speedroot.c", "src\xhci\xhci_caps.c", "src\xhci\xhci_link.c", "src\xhci\xhci_core.c", "src\xhci\xhci_enum.c", "src\xhci\xhci_tol.c", "tests\host\x98_speedroot_rest.c", "tests\host\configdma_fake.c")
foreach ($t in @("test_xhci_ep0ctl", "test_xhci_enumctl", "test_x98_enumport", "test_x98_speedroot")) {
    $Tests[$t] += @("src\xhci\xhci_log.c")
}
$Tests["test_x98_cmdage"] = @("tests\host\test_x98_cmdage.c", "src\xhci\xhci_tol.c", "tests\host\x98_cmdage_rest.c")
# The xHCI core's cancel marks (design record 0047, slice 1): the test
# includes the pipe engine's file and links the pure xhci_pipe.c (its
# isochronous path, slice 2), its other calls stubbed.
$Tests["test_xhci_xfermark"] = @("tests\host\test_xhci_xfermark.c", "src\xhci\xhci_pipe.c")
# The xHCI core's isochronous path on the contract's transfer (design
# record 0047, slice 2): the test includes the pipe engine's file and links
# the pure xhci_pipe.c, the engine and the host stubbed.
$Tests["test_xhci_iso"] = @("tests\host\test_xhci_iso.c", "src\xhci\xhci_pipe.c")
# The xHCI core's isochronous publication over the real frame reads (design
# record 0063, step 2x, section 8): the test includes src\xhci\xhci_init.c
# with its two host services redirected to a model and src\xhci\xhci_xferio.c
# with the engine stubbed, and links the pure xhci_pipe.c and xhci_frameax.c.
# The rest of xhci_init.c, which the frame reads do not reach, is stubbed in
# the test itself, so the file links whole under both compilers without
# function-level linking options.
$Tests["test_xhci_isopub"] = @("tests\host\test_xhci_isopub.c", "src\xhci\xhci_pipe.c", "src\xhci\xhci_frameax.c")
# The frame axis's lap guard (design record 0063, step 2x): the test
# includes src\xhci\xhci_frameax.c, which is pure.
$Tests["test_xhci_frameax"] = @("tests\host\test_xhci_frameax.c")
# The xHCI core's part of a record's fill (design record 0047, slice 3), on
# test_xhci_iso.c's stubs.
$Tests["test_xhci_fill"] = @("tests\host\test_xhci_fill.c", "src\xhci\xhci_pipe.c")
$Tests["test_xhci_packetalign"] = @("tests\host\test_xhci_packetalign.c", "src\xhci\xhci_quirk.c", "src\xhci\xhci_tol.c", "src\xhci\xhci_xpipe.c", "src\xhci\xhci_xfer.c", "src\xhci\xhci_ring.c", "src\xhci\xhci_stream.c")
# The xHCI core's pre-pass (design record 0039, its commit 3): the test
# includes src\xhci\xhci_ctl.c and links the pure tolerance rules
# and record 0038's helper, the rest of its calls stubbed.
$Tests["test_xhci_ctl"] = @("tests\host\test_xhci_ctl.c", "src\xhci\xhci_tol.c", "src\common\rdcukept.c",
    "src\xhci\xhci_msg4ctl.c", "src\xhci\xhci_msg4.c")
# The stop's entry and the power gate on a model of the WDM host's thread
# (design record 0039, section 10): the model alone.
$Tests["test_xhci_gate"] = @("tests\host\test_xhci_gate.c")
# The xHCI core's staging copies through the host's mapping (design record
# 0047, slice 4): the test includes staging's file and its pure half, as
# test_xhci_dmakeep does.
$Tests["test_xhci_isofill"] = @("tests\host\test_xhci_isofill.c", "src\xhci\xhci_pipe.c")
$Tests["test_xhci_isostageopen"] = @("tests\host\test_xhci_isostageopen.c", "src\xhci\xhci_ring.c")
$Tests["test_xhci_isostage"] = @("tests\host\test_xhci_isostage.c", "src\xhci\xhci_ring.c")
$Tests["test_xhci_stagecopy"] = @("tests\host\test_xhci_stagecopy.c", "src\xhci\xhci_ring.c")
# The xHCI core's claim and start of a record (design record 0047, slice
# 5), on test_xhci_iso.c's stubs.
$Tests["test_xhci_claim"] = @("tests\host\test_xhci_claim.c", "src\xhci\xhci_pipe.c")
# The xHCI core's completion pass (design record 0047, slice 6), on
# test_xhci_claim.c's fake engine.
$Tests["test_xhci_done"] = @("tests\host\test_xhci_done.c", "src\xhci\xhci_pipe.c")
# The doorbell rung again after a completion with another TD queued (design
# record 0070, section 5), on test_xhci_done.c's fakes.
$Tests["test_xhci_ringagain"] = @("tests\host\test_xhci_ringagain.c", "src\xhci\xhci_pipe.c")
# The xHCI core's parts of a function PDO's cancel, the pipe's wait and
# the device's departure (design record 0047, slice 7).
$Tests["test_xhci_gone"] = @("tests\host\test_xhci_gone.c", "src\xhci\xhci_pipe.c")
# The xHCI core's direct-path chunk plan and wide claim (design record
# 0058, step 2), on test_xhci_fill.c's stubs: the test includes the pipe
# engine's file and links xhci_xpipe.c, whose XhciXpipeEligible the claim
# calls.
$Tests["test_xhci_plan"] = @("tests\host\test_xhci_plan.c", "src\xhci\xhci_pipe.c", "src\xhci\xhci_xpipe.c")
# The xHCI core's promotion of a wide record (design record 0058, step
# 3), on test_xhci_plan.c's stubs: the test includes the pipe engine's
# file and links xhci_xpipe.c, whose XhciXpipePromote decides and whose
# machine the promoted record runs.
$Tests["test_xhci_promote"] = @("tests\host\test_xhci_promote.c", "src\xhci\xhci_pipe.c", "src\xhci\xhci_xpipe.c")
# The xHCI core's wide pool open and close (design record 0058, step 4),
# on test_xhci_promote.c's stubs: the test includes the pipe engine's file
# and links xhci_pipe.c and xhci_xpipe.c, as that test does.
$Tests["test_xhci_wideopen"] = @("tests\host\test_xhci_wideopen.c", "src\xhci\xhci_pipe.c", "src\xhci\xhci_xpipe.c")
# The two hub classes record 0050's pair 3 moved into the xHCI core, on a
# fake endpoint 0 and a modelled clock: the test includes
# src\xhci\xhci_hubctl.c and xhci_sshubctl.c and links the core's pure files
# those call; the rest of their calls are the test's fakes.
$Tests["test_xhci_hubctl"] = @("tests\host\test_xhci_hubctl.c") + @("xhci_core", "xhci_hub", "xhci_sshub", "xhci_topo", "xhci_pipe", "xhci_enum", "xhci_link", "xhci_tol", "xhci_caps" |
    ForEach-Object { "src\xhci\$_.c" })
$Tests["test_x98_speedhub"] = @("tests\host\test_x98_speedhub.c", "src\xhci\xhci_core.c", "src\xhci\xhci_hub.c", "src\xhci\xhci_sshub.c", "src\xhci\xhci_topo.c", "src\xhci\xhci_pipe.c", "src\xhci\xhci_enum.c", "src\xhci\xhci_link.c", "src\xhci\xhci_tol.c", "src\xhci\xhci_caps.c")
# The xHCI core's staging open, drain, readings and close (design record
# 0047, slice 8), on test_xhci_dmakeep.c's fake host.
$Tests["test_xhci_stageopen"] = @("tests\host\test_xhci_stageopen.c", "src\xhci\xhci_ring.c")
$Tests["test_xhci_stageopen_qemu"] = $Tests["test_xhci_stageopen"]
# The kept transfers of a core on the host contract (design record 0038),
# src\common\rdcukept.c alone on the fake host of the host contract.
$Tests["test_kept"] = @("tests\host\test_kept.c", "src\common\rdcukept.c", "tests\host\fakehost.c")
# The contract form of src\include\usbhsvc.h, two controllers on the fake
# host of the host contract (design record 0056, section 9, step 1).
$Tests["test_hsvc"] = @("tests\host\test_hsvc.c", "tests\host\fakehost.c")
# The fake host of the host contract (design record 0006, roadmap task 1.5)
# and its self-test.
$Tests["test_fakehost"] = @("tests\host\test_fakehost.c", "tests\host\fakehost.c")
# The front of several cores, src\common\rdcufront.c, in its contract build,
# with three model cores and the image's list (design record 0056, step 5;
# record 0057, section 8); RDCU_ON_CONTRACT below.
$Tests["test_front"] = @("tests\host\test_front.c", "src\common\rdcufront.c")
# The isochronous slice's pure part, src\common\rdcuiso.c alone: the frame
# axis and the placement of a transfer's packets (design record 0063,
# step 1); no host, no controller, no define.
$Tests["test_hcwin"] = @("tests\host\test_hcwin.c", "src\common\rdcuhcwin.c")
$Tests["test_clock"] = @("tests\host\test_clock.c", "src\common\rdcuclock.c")
$Tests["test_isoslice"] = @("tests\host\test_isoslice.c", "src\common\rdcuiso.c")
$Tests["test_rdcupsw"] = @("tests\host\test_rdcupsw.c", "src\common\rdcupsw.c")
# The OHCI core on the contract with a model of its list processing and
# root hub (design record 0056, step 5c's rest): it includes
# src\ohci\hcohci.c, its table reached through the front over the shared
# layer's contract build, on the fake host; RDCU_ON_CONTRACT below.
$Tests["test_ohci_ctm"] = @("tests\host\test_ohci_ctm.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcufront.c",
    "src\common\rdcuctl.c", "src\common\usbxfer.c", "src\common\usbenum.c", "src\common\usbhub.c",
    "src\common\usbclass.c", "src\common\usbutil.c", "src\common\dmapool.c", "src\common\usbsched.c",
    "src\common\rdcudev.c", "src\common\rdcukept.c", "src\common\usbiso.c", "src\common\rdcuiso.c")
$Tests["test_x98_ohci"] = @("tests\host\test_x98_ohci.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcufront.c",
    "src\common\rdcuctl.c", "src\common\usbxfer.c", "src\common\usbenum.c", "src\common\usbhub.c",
    "src\common\usbclass.c", "src\common\usbutil.c", "src\common\dmapool.c", "src\common\usbsched.c",
    "src\common\rdcudev.c", "src\common\rdcukept.c", "src\common\usbiso.c", "src\common\rdcuiso.c")
# src\common's contract build (design record 0056, step 5b): rdcuctl.c and
# the units it serves, built with RDCU_ON_CONTRACT, driven through a model
# core on the fake host of the host contract; RDCU_ON_CONTRACT below.
$Tests["test_ctlcommon"] = @("tests\host\test_ctlcommon.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcuctl.c",
    "src\common\usbxfer.c", "src\common\usbenum.c", "src\common\usbhub.c", "src\common\usbclass.c",
    "src\common\usbutil.c", "src\common\dmapool.c", "src\common\rdcudev.c", "src\common\rdcukept.c",
    "src\common\usbiso.c", "src\common\rdcuiso.c")
# The OHCI core on the contract (design record 0056, step 5c): it includes
# src\ohci\hcohci.c, its table reached through the front over the shared
# layer's contract build, on the fake host; RDCU_ON_CONTRACT below.
$Tests["test_ohci_ct"] = @("tests\host\test_ohci_ct.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcufront.c",
    "src\common\rdcuctl.c", "src\common\usbxfer.c", "src\common\usbenum.c", "tests\host\irq_release_hub.c",
    "src\common\usbclass.c", "src\common\usbutil.c", "src\common\dmapool.c", "src\common\usbsched.c",
    "src\common\rdcudev.c", "src\common\rdcukept.c", "src\common\usbiso.c", "src\common\rdcuiso.c")
# The interim seam's OHCI cases moved onto the fake host of the contract
# (release 2, task 2.3-2; docs/testing/seam-cases-ohci.md): each includes
# test_ohci_ct.c (ctirq, ctdone) or test_ohci_ctm.c (ctsched, ctparts) for
# its model and runs its own cases; RDCU_ON_CONTRACT below.
$Tests["test_ohci_ctirq"] = @("tests\host\test_ohci_ctirq.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcufront.c",
    "src\common\rdcuctl.c", "src\common\usbxfer.c", "src\common\usbenum.c", "tests\host\irq_release_hub.c",
    "src\common\usbclass.c", "src\common\usbutil.c", "src\common\dmapool.c", "src\common\usbsched.c",
    "src\common\rdcudev.c", "src\common\rdcukept.c", "src\common\usbiso.c", "src\common\rdcuiso.c")
$Tests["test_ohci_ctdone"] = @("tests\host\test_ohci_ctdone.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcufront.c",
    "src\common\rdcuctl.c", "src\common\usbxfer.c", "src\common\usbenum.c", "tests\host\irq_release_hub.c",
    "src\common\usbclass.c", "src\common\usbutil.c", "src\common\dmapool.c", "src\common\usbsched.c",
    "src\common\rdcudev.c", "src\common\rdcukept.c", "src\common\usbiso.c", "src\common\rdcuiso.c")
$Tests["test_ohci_ctsched"] = @("tests\host\test_ohci_ctsched.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcufront.c",
    "src\common\rdcuctl.c", "src\common\usbxfer.c", "src\common\usbenum.c", "src\common\usbhub.c",
    "src\common\usbclass.c", "src\common\usbutil.c", "src\common\dmapool.c", "src\common\usbsched.c",
    "src\common\rdcudev.c", "src\common\rdcukept.c", "src\common\usbiso.c", "src\common\rdcuiso.c")
$Tests["test_ohci_ctparts"] = @("tests\host\test_ohci_ctparts.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcufront.c",
    "src\common\rdcuctl.c", "src\common\usbxfer.c", "src\common\usbenum.c", "src\common\usbhub.c",
    "src\common\usbclass.c", "src\common\usbutil.c", "src\common\dmapool.c", "src\common\usbsched.c",
    "src\common\rdcudev.c", "src\common\rdcukept.c", "src\common\usbiso.c", "src\common\rdcuiso.c")
# Queue hardware models and descriptor publication on the fake host.
$Tests["test_qfake"] = @("tests\host\test_qfake.c", "tests\host\fakehost.c")
# The device layer of src\common's contract build (design record 0056,
# step 7): src\common\rdcudev.c over the shared layer, driven through a
# model core on the fake host of the host contract; RDCU_ON_CONTRACT below.
$Tests["test_ctdev"] = @("tests\host\test_ctdev.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcudev.c",
    "src\common\rdcuctl.c", "src\common\rdcukept.c", "src\common\usbxfer.c", "src\common\usbenum.c",
    "src\common\usbhub.c", "src\common\usbclass.c", "src\common\usbutil.c", "src\common\dmapool.c",
    "src\common\usbiso.c", "src\common\rdcuiso.c", "src\xhci\xhci_func.c")
# The interim seam's cases of the shared layer moved onto the fake host of
# the contract (release 2, task 2.3-2; docs/testing/seam-cases-common.md),
# over the model core of tests\host\ct_model.h: test_ct_drain includes
# src\common\usbxfer.c and dmapool.c, test_ct_hub and test_ct_sleep
# include src\common\usbhub.c, test_ct_irqthread includes usbxfer.c, so
# each links the rest of the shared layer; RDCU_ON_CONTRACT below.
$Tests["test_ct_drain"] = @("tests\host\test_ct_drain.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcuctl.c",
    "src\common\usbenum.c", "src\common\usbhub.c", "src\common\usbclass.c", "src\common\usbutil.c",
    "src\common\rdcudev.c", "src\common\rdcukept.c", "src\common\usbiso.c", "src\common\rdcuiso.c")
$Tests["test_ct_hub"] = @("tests\host\test_ct_hub.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcuctl.c",
    "src\common\usbxfer.c", "src\common\usbenum.c", "src\common\usbclass.c", "src\common\usbutil.c",
    "src\common\dmapool.c", "src\common\rdcudev.c", "src\common\rdcukept.c", "src\common\usbiso.c",
    "src\common\rdcuiso.c")
$Tests["test_ct_sleep"] = @("tests\host\test_ct_sleep.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcuctl.c",
    "src\common\usbxfer.c", "src\common\usbenum.c", "src\common\usbclass.c", "src\common\usbutil.c",
    "src\common\dmapool.c", "src\common\rdcudev.c", "src\common\rdcukept.c", "src\common\usbiso.c",
    "src\common\rdcuiso.c")
$Tests["test_ct_irqthread"] = @("tests\host\test_ct_irqthread.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcuctl.c",
    "src\common\usbenum.c", "src\common\usbhub.c", "src\common\usbclass.c", "src\common\usbutil.c",
    "src\common\dmapool.c", "src\common\rdcudev.c", "src\common\rdcukept.c", "src\common\usbiso.c",
    "src\common\rdcuiso.c")
# test_ct_iso reads src\common\usbiso.c alone, on a controller made by hand.
$Tests["test_ct_iso"] = @("tests\host\test_ct_iso.c", "tests\host\fakehost.c", "src\common\usbiso.c", "src\common\rdcuiso.c",
    "src\common\usbutil.c")
# The UHCI core on the host contract (design record 0056, step 6):
# src\uhci\hcuhci.c, which the test includes, through its table and the
# front over src\common's contract build, against a register model on the
# fake host of the host contract; RDCU_ON_CONTRACT below.
$Tests["test_uhci_ct"] = @("tests\host\test_uhci_ct.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcuctl.c",
    "src\common\rdcufront.c", "src\common\usbxfer.c", "src\common\usbenum.c", "tests\host\irq_release_hub.c",
    "src\common\usbclass.c", "src\common\usbutil.c", "src\common\dmapool.c", "src\common\usbsched.c",
    "src\common\rdcudev.c", "src\common\rdcukept.c", "src\common\usbiso.c", "src\common\rdcuiso.c")
$Tests["test_x98_uhci"] = @("tests\host\test_x98_uhci.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcuctl.c",
    "src\common\rdcufront.c", "src\common\usbxfer.c", "src\common\usbenum.c", "tests\host\irq_release_hub.c",
    "src\common\usbclass.c", "src\common\usbutil.c", "src\common\dmapool.c", "src\common\usbsched.c",
    "src\common\rdcudev.c", "src\common\rdcukept.c", "src\common\usbiso.c", "src\common\rdcuiso.c")
# The interim seam's UHCI cases moved onto the fake host of the contract
# (release 2, task 2.3-2; docs/testing/seam-cases-uhci.md): each includes
# test_uhci_ct.c for its model and runs its own cases; RDCU_ON_CONTRACT below.
$Tests["test_uhci_ctirq"] = @("tests\host\test_uhci_ctirq.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcuctl.c",
    "src\common\rdcufront.c", "src\common\usbxfer.c", "src\common\usbenum.c", "tests\host\irq_release_hub.c",
    "src\common\usbclass.c", "src\common\usbutil.c", "src\common\dmapool.c", "src\common\usbsched.c",
    "src\common\rdcudev.c", "src\common\rdcukept.c", "src\common\usbiso.c", "src\common\rdcuiso.c")
$Tests["test_uhci_ctsched"] = @("tests\host\test_uhci_ctsched.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcuctl.c",
    "src\common\rdcufront.c", "src\common\usbxfer.c", "src\common\usbenum.c", "tests\host\irq_release_hub.c",
    "src\common\usbclass.c", "src\common\usbutil.c", "src\common\dmapool.c", "src\common\usbsched.c",
    "src\common\rdcudev.c", "src\common\rdcukept.c", "src\common\usbiso.c", "src\common\rdcuiso.c")
# The EHCI core on the host contract (design record 0056, step 6): it
# includes src\ehci\hcehci.c, built with RDCU_ON_CONTRACT, its table
# RdcuCoreEhci over the shared layer's contract build, against a register
# model, the host's halt on a second thread (a fiber); RDCU_ON_CONTRACT below.
$Tests["test_ehci_ct"] = @("tests\host\test_ehci_ct.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcuctl.c",
    "src\common\usbxfer.c", "src\common\usbenum.c", "tests\host\irq_release_hub.c", "src\common\usbclass.c",
    "src\common\usbutil.c", "src\common\dmapool.c", "src\common\usbsched.c", "src\common\rdcudev.c",
    "src\common\rdcukept.c", "src\common\usbiso.c", "src\common\rdcuiso.c")
$Tests["test_x98_ehci"] = @("tests\host\test_x98_ehci.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcuctl.c",
    "src\common\usbxfer.c", "src\common\usbenum.c", "tests\host\irq_release_hub.c", "src\common\usbclass.c",
    "src\common\usbutil.c", "src\common\dmapool.c", "src\common\usbsched.c", "src\common\rdcudev.c",
    "src\common\rdcukept.c", "src\common\usbiso.c", "src\common\rdcuiso.c")
# The interim seam's EHCI cases of chip fixes, take-over, companion mode,
# hand-back, interrupt path, stop and doorbell, moved onto the fake host of
# the contract (release 2, task 2.3-2; docs/testing/seam-cases-ehcia.md):
# each includes test_ehci_ct.c for its model and runs its own cases;
# RDCU_ON_CONTRACT and test_ehci_ct's FH_DMA_MAX below.
$Tests["test_ehci_ctchip"] = @("tests\host\test_ehci_ctchip.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcuctl.c",
    "src\common\usbxfer.c", "src\common\usbenum.c", "tests\host\irq_release_hub.c", "src\common\usbclass.c",
    "src\common\usbutil.c", "src\common\dmapool.c", "src\common\usbsched.c", "src\common\rdcudev.c",
    "src\common\rdcukept.c", "src\common\usbiso.c", "src\common\rdcuiso.c")
$Tests["test_ehci_ctirq"] = @("tests\host\test_ehci_ctirq.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcuctl.c",
    "src\common\usbxfer.c", "src\common\usbenum.c", "tests\host\irq_release_hub.c", "src\common\usbclass.c",
    "src\common\usbutil.c", "src\common\dmapool.c", "src\common\usbsched.c", "src\common\rdcudev.c",
    "src\common\rdcukept.c", "src\common\usbiso.c", "src\common\rdcuiso.c")
# The interim seam's EHCI cases of the schedule, the zero-length packet,
# the control split and the sleep, moved onto the fake host of the contract
# (release 2, task 2.3-2; docs/testing/seam-cases-ehcib.md): each includes
# test_ehci_ct.c for its model and runs its own cases; RDCU_ON_CONTRACT and
# test_ehci_ct's FH_DMA_MAX below.
$Tests["test_ehci_ctsched"] = @("tests\host\test_ehci_ctsched.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcuctl.c",
    "src\common\usbxfer.c", "src\common\usbenum.c", "tests\host\irq_release_hub.c", "src\common\usbclass.c",
    "src\common\usbutil.c", "src\common\dmapool.c", "src\common\usbsched.c", "src\common\rdcudev.c",
    "src\common\rdcukept.c", "src\common\usbiso.c", "src\common\rdcuiso.c")
$Tests["test_ehci_ctsplit"] = @("tests\host\test_ehci_ctsplit.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcuctl.c",
    "src\common\usbxfer.c", "src\common\usbenum.c", "tests\host\irq_release_hub.c", "src\common\usbclass.c",
    "src\common\usbutil.c", "src\common\dmapool.c", "src\common\usbsched.c", "src\common\rdcudev.c",
    "src\common\rdcukept.c", "src\common\usbiso.c", "src\common\rdcuiso.c")
$Tests["test_ehci_ctsleep"] = @("tests\host\test_ehci_ctsleep.c", "src\common\usblogw.c", "tests\host\fakehost.c", "src\common\rdcuctl.c",
    "src\common\usbxfer.c", "src\common\usbenum.c", "tests\host\irq_release_hub.c", "src\common\usbclass.c",
    "src\common\usbutil.c", "src\common\dmapool.c", "src\common\usbsched.c", "src\common\rdcudev.c",
    "src\common\rdcukept.c", "src\common\usbiso.c", "src\common\rdcuiso.c")
# xHCI98's suites of the connection manager's tiers A and P (roadmap task
# 5.5), from tests\xhci98, each over the files of src\usb4 that
# tests\xhci98\run-host-tests.cmd links with it, the host interface modelled
# in tbt_fake.h and the USB4 fabric in u4_fakefab.c; built with XHCI_HOST_TEST
# as that runner builds them.
# The xHCI core's part of the log's export (design record 0060, step 2b):
# the test includes src\xhci\xhci_logx.c and links xHCI98's note ring and
# the export's pure helpers, the controller lock a stub of its own.
$Tests["test_xhci_logx"] = @("tests\host\test_xhci_logx.c", "src\xhci\xhci_log.c", "src\common\usblogw.c")
$Defines = @{}
$Defines["test_x98_cfgdeq_qemu"] = @("XHCI_HOST_TEST", "XHCI_FLAVOUR_QEMU")
$Defines["test_xhci_stageopen_qemu"] = @("XHCI_FLAVOUR_QEMU")
$Defines["test_xhci_adapt"] = @("RDCU_ON_CONTRACT")
$Defines["test_front"] = @("RDCU_ON_CONTRACT")
$Defines["test_ohci_ctm"] = @("RDCU_ON_CONTRACT")
$Defines["test_x98_ohci"] = @("RDCU_ON_CONTRACT")
$Defines["test_ctlcommon"] = @("RDCU_ON_CONTRACT")
$Defines["test_logx_ct"] = @("RDCU_ON_CONTRACT")
$Defines["test_ohci_ct"] = @("RDCU_ON_CONTRACT")
$Defines["test_ohci_ctirq"] = @("RDCU_ON_CONTRACT")
$Defines["test_ohci_ctdone"] = @("RDCU_ON_CONTRACT")
$Defines["test_ohci_ctsched"] = @("RDCU_ON_CONTRACT")
$Defines["test_ohci_ctparts"] = @("RDCU_ON_CONTRACT")
$Defines["test_ctdev"] = @("RDCU_ON_CONTRACT")
$Defines["test_ct_drain"] = @("RDCU_ON_CONTRACT", "FH_DMA_MAX=600")
$Defines["test_ct_hub"] = @("RDCU_ON_CONTRACT")
$Defines["test_ct_sleep"] = @("RDCU_ON_CONTRACT")
$Defines["test_ct_irqthread"] = @("RDCU_ON_CONTRACT")
$Defines["test_ct_iso"] = @("RDCU_ON_CONTRACT")
$Defines["test_uhci_ct"] = @("RDCU_ON_CONTRACT")
$Defines["test_x98_uhci"] = @("RDCU_ON_CONTRACT")
$Defines["test_uhci_ctirq"] = @("RDCU_ON_CONTRACT")
$Defines["test_uhci_ctsched"] = @("RDCU_ON_CONTRACT")
$Defines["test_ehci_ct"] = @("RDCU_ON_CONTRACT", "FH_DMA_MAX=256")
$Defines["test_x98_ehci"] = @("RDCU_ON_CONTRACT")
$Defines["test_ehci_ctchip"] = @("RDCU_ON_CONTRACT", "FH_DMA_MAX=256")
$Defines["test_ehci_ctirq"] = @("RDCU_ON_CONTRACT", "FH_DMA_MAX=256")
$Defines["test_ehci_ctsched"] = @("RDCU_ON_CONTRACT", "FH_DMA_MAX=256")
$Defines["test_ehci_ctsplit"] = @("RDCU_ON_CONTRACT", "FH_DMA_MAX=256")
$Defines["test_ehci_ctsleep"] = @("RDCU_ON_CONTRACT", "FH_DMA_MAX=256")
# The include folders of the xHCI tests, before src\include and tests\host
# (record 0048, step 0): src\xhci; src\common after src\include. The
# connection manager's beside them (record 0051, step 0): src\usb4 after
# src\xhci, so that a suite includes the files of tiers A and P by bare name.
$XhciIncs = @("src\xhci", "src\usb4")
$XhciIncsAfter = @("src\common")
$XhciTests = @("test_xhci_packetalign", "test_xhci_waitbudget", "test_xhci_msg4", "test_xhci_msg4ctl", "test_xhci_tickctl", "test_xhci_timers", "test_xhci_dmakeep", "test_xhci_poller", "test_xhci_pages", "test_xhci_corestate", "test_xhci_ep0ctl", "test_xhci_xfermark", "test_xhci_iso", "test_xhci_isopub", "test_xhci_frameax","test_xhci_fill", "test_xhci_claim", "test_xhci_done", "test_xhci_ringagain", "test_xhci_gone", "test_xhci_plan", "test_xhci_promote", "test_xhci_wideopen", "test_xhci_stageopen", "test_xhci_stageopen_qemu", "test_xhci_stagecopy", "test_xhci_isofill", "test_xhci_isostage", "test_xhci_isostageopen", "test_xhci_ctl", "test_xhci_adapt", "test_xhci_logx")
$cmSuites = @{
    "test_cm" = @("cm\cm_vals.c")
    "test_tbt_ring" = @("cm\tbt_ring.c")
    "test_tbt_icm" = @("cm\tbt_icm.c", "cm\tbt_xdp.c", "cm\tbt_ring.c")
    "test_tbt_xdp" = @("cm\tbt_xdp.c", "cm\tbt_ring.c")
    "test_tbt_hw" = @("cm\cm_vals.c", "cm\tbt_hw.c", "cm\tbt_icm.c", "cm\tbt_xdp.c", "cm\tbt_ring.c")
    "test_tbt_topo" = @("cm\tbt_topo.c", "cm\tbt_chain.c")
    "test_tbt_brnum" = @("cm\tbt_brnum.c", "cm\tbt_topo.c")
    "test_cm_osc" = @("cm\cm_osc.c", "cm\cm_oscc.c")
    "test_cm_live" = @("cm\cm_live.c")
    "test_tbt_select" = @("cm\tbt_hw.c", "cm\tbt_icm.c", "cm\tbt_xdp.c", "cm\tbt_ring.c")
    "test_cm_dsd" = @("cm\cm_dsd.c")
    "test_cm_rirq" = @("cm\cm_rirq.c")
    "test_cm_net" = @("cm\cm_netr.c")
    "test_net_frame" = @("net\net_frame.c")
    "test_cm_status" = @("cm\cm_status.c")
    "test_cm_oscs" = @("cm\cm_oscs.c")
    "test_cm_oscs_rel" = @("cm\cm_oscs.c")
}
foreach ($t in @("test_u4cm", "test_u4v2", "test_u4xd")) {
    $cmSuites[$t] = @("tests\xhci98\u4_fakefab.c", "cm\tbt_u4cm.c", "cm\tbt_xdp.c", "cm\tbt_hw.c", "cm\tbt_icm.c", "cm\tbt_ring.c")
}
foreach ($t in $cmSuites.Keys) {
    # The suite and its fakes in tests\xhci98 since record 0051, step 3; the
    # files of tiers A and P in src\usb4 since its step 2. test_cm_oscs_rel
    # is test_cm_oscs.c built with CM_OSCP_RELEASE (record 0064, section 4).
    $Tests[$t] = @("tests\xhci98\" + ($t -replace '_rel$', '') + ".c") + @($cmSuites[$t] | ForEach-Object {
            if ($_ -like "tests\*") { $_ } else { "src\usb4\" + ($_ -replace '^(cm|net)\\', '') } })
    $Defines[$t] = @("XHCI_HOST_TEST")
    if ($t -like "*_rel") { $Defines[$t] += "CM_OSCP_RELEASE" }
    $XhciTests += $t
}

# xHCI98's suites of the xHCI core (roadmap task 4.9), from tests\xhci98,
# each over the files of src\xhci that tests\xhci98\run-host-tests.cmd links
# with it, built with XHCI_HOST_TEST as that runner builds them.
$xcoreSuites = [ordered]@{
    "test_membuf" = @("src\xhci\xhci_mem.c")
    "test_packet" = @()
    "test_list" = @()
    "test_ring" = @("src\xhci\xhci_ring.c")
    "test_cmd" = @("src\xhci\xhci_ring.c", "src\xhci\xhci_xfer.c", "src\xhci\xhci_tol.c", "src\xhci\xhci_log.c", "src\xhci\xhci_xpipe.c", "src\xhci\xhci_caps.c", "src\xhci\xhci_mem.c", "src\xhci\xhci_port.c", "src\xhci\xhci_quirk.c", "src\xhci\xhci_stage.c", "src\xhci\xhci_cmdtimer.c", "src\xhci\xhci_frameax.c")
    "test_caps" = @("src\xhci\xhci_caps.c")
    "test_port" = @("src\xhci\xhci_port.c", "src\xhci\xhci_caps.c")
    "test_ctx" = @("src\xhci\xhci_ctx.c", "src\xhci\xhci_mem.c")
    "test_topo" = @("src\xhci\xhci_topo.c")
    "test_xfer" = @("src\xhci\xhci_xfer.c", "src\xhci\xhci_ring.c", "src\xhci\xhci_tol.c", "src\xhci\xhci_xpipe.c")
    "test_iso" = @("src\xhci\xhci_xfer.c", "src\xhci\xhci_ring.c", "src\xhci\xhci_tol.c")
    "test_td" = @("src\xhci\xhci_xfer.c", "src\xhci\xhci_ring.c", "src\xhci\xhci_pipe.c", "src\xhci\xhci_tol.c", "src\xhci\xhci_xpipe.c")
    "test_enum" = @("src\xhci\xhci_enum.c")
    "test_link" = @("src\xhci\xhci_link.c", "src\xhci\xhci_port.c", "src\xhci\xhci_caps.c", "src\xhci\xhci_enum.c", "src\xhci\xhci_ctx.c", "src\xhci\xhci_mem.c")
    "test_pipe" = @("src\xhci\xhci_pipe.c")
    "test_func" = @("src\xhci\xhci_func.c")
    "test_hub" = @("src\xhci\xhci_hub.c", "src\xhci\xhci_pipe.c")
    "test_sshub" = @("src\xhci\xhci_sshub.c", "src\xhci\xhci_hub.c", "src\xhci\xhci_caps.c")
    "test_stream" = @("src\xhci\xhci_stream.c", "src\xhci\xhci_quirk.c")
    "test_xport" = @("src\xhci\xhci_xport.c")
    "test_bot" = @("src\xhci\xhci_bot.c")
    "test_psw" = @("src\xhci\xhci_psw.c")
    "test_pirq" = @("src\xhci\xhci_pirq.c")
    "test_tol" = @("src\xhci\xhci_tol.c", "src\xhci\xhci_pipe.c", "src\xhci\xhci_enum.c")
    "test_retry" = @("src\xhci\xhci_retry.c", "src\xhci\xhci_tol.c", "src\xhci\xhci_pipe.c")
    "test_strict" = @("src\xhci\xhci_strict.c")
    "test_inj" = @("src\xhci\xhci_inj.c", "src\xhci\xhci_caps.c")
    "test_susp" = @("src\xhci\xhci_susp.c")
    "test_log" = @("src\xhci\xhci_log.c")
    "test_dbg" = @()
    "test_desc" = @("src\xhci\xhci_desc.c", "src\xhci\xhci_ctx.c", "src\xhci\xhci_mem.c")
    "test_xpipe" = @("src\xhci\xhci_xpipe.c")
    "test_stage" = @("src\xhci\xhci_stage.c")
    "test_poll" = @("src\xhci\xhci_poll.c")
    "test_quirk" = @("src\xhci\xhci_quirk.c")
    "test_own" = @("src\xhci\xhci_own.c")
}
foreach ($t in $xcoreSuites.Keys) {
    $Tests[$t] = @("tests\xhci98\$t.c") + @($xcoreSuites[$t])
    $Defines[$t] = @("XHCI_HOST_TEST")
    $XhciTests += $t
}
# The stale high halves of the 64-bit base registers zeroed before the reset
# (design record 0069): the test includes src\xhci\xhci_init.c and
# xhci_cmd.c as test_cmd does, on its own model of the registers and of the
# PCI Command register, with test_cmd's files linked.
$Tests["test_xhci_zero64"] = @("tests\host\test_xhci_zero64.c") + @($xcoreSuites["test_cmd"])
$Defines["test_xhci_zero64"] = @("XHCI_HOST_TEST")
$XhciTests += "test_xhci_zero64"
# The firmware's time after the start's halt (design record 0071, section
# 5): the test includes src\xhci\xhci_init.c and xhci_cmd.c as
# test_xhci_zero64 does, on its own model of the registers, the timer's
# tick and the firmware, with test_cmd's files linked.
# Record 0073, section 7: the legacy-control write, on a fake BAR.
$Tests["test_xhci_legctl"] = @("tests\host\test_xhci_legctl.c") + @($xcoreSuites["test_cmd"])
$Defines["test_xhci_legctl"] = @("XHCI_HOST_TEST")
$XhciTests += "test_xhci_legctl"
$Tests["test_xhci_legctl_trace"] = $Tests["test_xhci_legctl"] + "src\xhci\xhci_dbg.c"
$Defines["test_xhci_legctl_trace"] = @("XHCI_HOST_TEST", "DBG=1", "XHCI_DBG_LIVE")
$XhciTests += "test_xhci_legctl_trace"
$Tests["test_xhci_fwhalt"] = @("tests\host\test_xhci_fwhalt.c") + @($xcoreSuites["test_cmd"])
$Defines["test_xhci_fwhalt"] = @("XHCI_HOST_TEST")
$XhciTests += "test_xhci_fwhalt"

# The Renesas no-firmware log line at the start's reset and TD Size below
# xHCI 1.0 against that revision's rule at its boundaries (design record
# 0025, section 8): the test includes src\xhci\xhci_init.c as the zero64 test
# does, with test_cmd's files linked.
$Tests["test_xhci_quirk96"] = @("tests\host\test_xhci_quirk96.c") + @($xcoreSuites["test_cmd"])
$Defines["test_xhci_quirk96"] = @("XHCI_HOST_TEST")
$XhciTests += "test_xhci_quirk96"
# The removed latch (design record 0070, section 5): the test includes
# src\xhci\xhci_pci.c and xhci_evt.c, on its own model of the registers,
# the event ring and the drain's calls.
$Tests["test_xhci_gonelatch"] = @("tests\host\test_xhci_gonelatch.c")
$Defines["test_xhci_gonelatch"] = @("XHCI_HOST_TEST")
$XhciTests += "test_xhci_gonelatch"
# The same, built as the test build's flavour, whose injections the doorbell
# asks after the latch.
$Tests["test_xhci_gonelatch_qemu"] = @("tests\host\test_xhci_gonelatch.c")
$Defines["test_xhci_gonelatch_qemu"] = @("XHCI_HOST_TEST", "XHCI_FLAVOUR_QEMU")
$XhciTests += "test_xhci_gonelatch_qemu"

# Three xHCI executor-move units with no controller (docs/testing/
# xhci-executor-units.md): the snapshot's HCD region's layout, the five
# call-outs the core answers itself with the queue sums, and a reset
# request's reason record over the real reason ring, xhci_tol.c linked.
$Tests["test_xhci_snap"] = @("tests\host\test_xhci_snap.c")
$Tests["test_xhci_devcall"] = @("tests\host\test_xhci_devcall.c")
$Tests["test_xhci_whyrec"] = @("tests\host\test_xhci_whyrec.c", "src\xhci\xhci_tol.c")
foreach ($t in @("test_xhci_snap", "test_xhci_devcall", "test_xhci_whyrec")) {
    $Defines[$t] = @("XHCI_HOST_TEST")
    $XhciTests += $t
}

# The connection manager's adapter (design record 0051, section 8): each test
# includes src\usb4\rdcutbt.c and links tiers A over xHCI98's fake fabric, as
# the suites above do, from where the suites lie. test_tbt_adapt is on the
# fake host of the host contract; test_tbt_park on the VxD helpers' executor,
# its services written in it.
$cmFakes = "tests\xhci98"
$XhciIncsAfter += $cmFakes
# The view (record 0064, section 3): rdcutbv.c and the status record's
# builder beside the adapter.
$tierA = @("$cmFakes\u4_fakefab.c") + @("tbt_u4cm", "tbt_xdp", "tbt_hw", "tbt_icm", "tbt_ring", "cm_live", "cm_vals", "rdcutbv", "cm_status" |
    ForEach-Object { "src\usb4\$_.c" })
$Tests["test_tbt_adapt"] = @("tests\host\test_tbt_adapt.c", "tests\host\fakehost.c") + $tierA
$Defines["test_tbt_adapt"] = @("XHCI_HOST_TEST")
$XhciTests += @("test_tbt_adapt", "test_tbt_park")

# PCI Express hot plug done by the driver (design record 0059, section 7):
# src\usb4\tbt_pcihp.c over tbt_brnum.c and tbt_topo.c, against a modelled
# configuration space written in the test; test_harness.h from tests\xhci98.
$Tests["test_pcihp"] = @("tests\host\test_pcihp.c", "src\usb4\tbt_pcihp.c", "src\usb4\tbt_brnum.c", "src\usb4\tbt_topo.c")
$XhciTests += @("test_pcihp")
# Its part of the contract (record 0059, step 2): src\usb4\rdcupcihp.c, the
# test including test_pcihp.c's model and writing the services itself.
$Tests["test_pcihp_ct"] = @("tests\host\test_pcihp_ct.c", "src\usb4\rdcupcihp.c", "src\usb4\tbt_pcihp.c", "src\usb4\tbt_brnum.c", "src\usb4\tbt_topo.c")
$XhciTests += @("test_pcihp_ct")
$XhciTests += @("test_xhci_streamgrant", "test_xhci_hubctl", "test_xhci_enumctl", "test_xhci_cfgctl", "test_xhci_cfgqueue", "test_xhci_cfgqueue_host")
$XhciTests += @("test_x98_speedroot", "test_x98_speedhub", "test_x98_resetorder", "test_x98_cfgdeq", "test_x98_cfgdeq_qemu", "test_x98_enumport", "test_x98_cmdage")
# The controller services of the executor move (src\xhci, arrived from the bus
# driver by scripts\arrival\hcd-ranges.json): each test includes its unit and
# links what the unit calls that is pure, the rest of its calls a fake host in
# the test; docs\testing\xhci-executor-units.md.
$Tests["test_xhci_ctltimers"] = @("tests\host\test_xhci_ctltimers.c", "src\xhci\xhci_timers.c")
$Defines["test_xhci_ctltimers"] = @("XHCI_HOST_TEST")
$Tests["test_xhci_reset"] = @("tests\host\test_xhci_reset.c", "src\xhci\xhci_tol.c", "src\xhci\xhci_whyrec.c")
$Defines["test_xhci_reset"] = @("XHCI_HOST_TEST")
$Tests["test_xhci_botctl"] = @("tests\host\test_xhci_botctl.c", "tests\host\fakehost.c", "src\xhci\xhci_bot.c")
$Defines["test_xhci_botctl"] = @("XHCI_HOST_TEST")
$Tests["test_xhci_botctl_qemu"] = $Tests["test_xhci_botctl"]
$Defines["test_xhci_botctl_qemu"] = @("XHCI_HOST_TEST", "XHCI_FLAVOUR_QEMU")
$XhciTests += @("test_xhci_botctl", "test_xhci_botctl_qemu")
$Tests["test_xhci_retryburst"] = @("tests\host\test_xhci_retryburst.c")
$Tests["test_xhci_retryresume"] = @("tests\host\test_xhci_retryresume.c")
$Defines["test_xhci_retryburst"] = @("XHCI_HOST_TEST")
$Defines["test_xhci_retryresume"] = @("XHCI_HOST_TEST")
$XhciTests += @("test_xhci_retryresume", "test_xhci_retryburst")
$Tests["test_xhci_retryburst_qemu"] = @("tests\host\test_xhci_retryburst.c")
$Defines["test_xhci_retryburst_qemu"] = @("XHCI_HOST_TEST", "XHCI_FLAVOUR_QEMU")
$XhciTests += @("test_xhci_retryburst_qemu")

$Tests["test_xhci_testctl"] = @("tests\host\test_xhci_testctl.c", "src\xhci\xhci_testctl.c",
    "src\xhci\xhci_inj.c", "src\xhci\xhci_caps.c", "src\xhci\xhci_ring.c",
    "src\xhci\xhci_stream.c", "src\xhci\xhci_quirk.c", "src\xhci\xhci_mem.c", "src\xhci\xhci_port.c", "src\xhci\xhci_timers.c")
$Defines["test_xhci_testctl"] = @("XHCI_FLAVOUR_QEMU")
$XhciTests += @("test_xhci_testctl")

$Tests["test_xhci_stagecontract"] = @("tests\host\test_xhci_stagecontract.c", "src\xhci\xhci_stagecontract.c", "src\xhci\xhci_stage.c")
$Defines["test_xhci_stagecontract"] = @("XHCI_HOST_TEST")
$Tests["test_xhci_stagecontract_qemu"] = $Tests["test_xhci_stagecontract"].Clone()
$Defines["test_xhci_stagecontract_qemu"] = @("XHCI_HOST_TEST", "XHCI_FLAVOUR_QEMU")
$XhciTests += @("test_xhci_stagecontract", "test_xhci_stagecontract_qemu")
$Tests["test_xhci_retryctl"] = @("tests\host\test_xhci_retryctl.c", "src\xhci\xhci_retry.c", "src\xhci\xhci_tol.c")
$Defines["test_xhci_retryctl"] = @("XHCI_HOST_TEST")
$Defines["test_xhci_readers"] = @("XHCI_HOST_TEST")
$Tests["test_xhci_readers"] = @("tests\host\test_xhci_readers.c")
$Tests["test_xhci_quirkctl"] = @("tests\host\test_xhci_quirkctl.c", "src\xhci\xhci_quirk.c")
$Defines["test_xhci_quirkctl"] = @("XHCI_HOST_TEST")
$Tests["test_xhci_quirkctl_qemu"] = $Tests["test_xhci_quirkctl"]
$Defines["test_xhci_quirkctl_qemu"] = @("XHCI_HOST_TEST", "XHCI_FLAVOUR_QEMU")
$Tests["test_xhci_strictchk"] = @("tests\host\test_xhci_strictchk.c", "src\xhci\xhci_strict.c", "src\xhci\xhci_mem.c")
$Defines["test_xhci_strictchk"] = @("XHCI_HOST_TEST")
$Tests["test_xhci_cntrace"] = @("tests\host\test_xhci_cntrace.c")
$Defines["test_xhci_cntrace"] = @("XHCI_HOST_TEST")
$XhciTests += @("test_xhci_readers", "test_xhci_ctltimers", "test_xhci_reset", "test_xhci_retryctl", "test_xhci_quirkctl", "test_xhci_quirkctl_qemu", "test_xhci_strictchk", "test_xhci_cntrace")

# The adapter's device layer (design record 0061, step 4): test_xhci_adapt
# links it, its calls of the core's control transfers and speed decoding
# xadapt_devrest.c's counting stubs; test_xadapt_dev includes it, on the
# fake host through the front, those calls its own fakes.
$Tests["test_xhci_adapt"] += @("src\xhci\xhci_bot.c", "src\xhci\xhci_adapt_dev.c", "tests\host\xadapt_devrest.c")
# The log's part through the adapter's table (design record 0060, step 2c):
# the core's part, its note ring and the export's contract build with its
# pure helpers.
$Tests["test_xhci_adapt"] += @("src\xhci\xhci_logx.c", "src\xhci\xhci_log.c", "src\common\usblogx.c",
    "src\common\usblogw.c", "src\xhci\xhci_susp.c", "src\xhci\xhci_func.c",
    "src\xhci\xhci_port.c", "src\xhci\xhci_link.c")
$Tests["test_xadapt_dev"] = @("tests\host\test_xadapt_dev.c", "tests\host\fakehost.c", "src\common\rdcufront.c")
$Defines["test_xadapt_dev"] = @("RDCU_ON_CONTRACT")
$XhciTests += @("test_xadapt_dev")
$Tests["test_xhci_isomap"] = @($Tests["test_xhci_adapt"] | Where-Object {
    $_ -ne "tests\host\xadapt_rest.c" -and $_ -ne "tests\host\test_xhci_adapt.c"
}) + @("tests\host\test_xhci_isomap.c", "tests\host\xisofill_rest.c", "tests\host\xisofill_engine.c")
$Defines["test_xhci_isomap"] = @("RDCU_ON_CONTRACT", "XHCI_HOST_TEST")
$XhciTests += "test_xhci_isomap"
$Tests["test_xhci_isobudget"] = @($Tests["test_xhci_cfgctl"] | Where-Object {
    $_ -ne "tests\host\test_xhci_cfgctl.c"
}) + @("tests\host\test_xhci_isobudget.c")
$Defines["test_xhci_isobudget"] = @("XHCI_ISOBUDGET_TEST")
$Tests["test_xhci_isobudget"] += "src\xhci\xhci_stage.c"
$XhciTests += "test_xhci_isobudget"
$Tests["test_xhci_isowrap"] = @("tests\host\test_xhci_isowrap.c",
    "src\xhci\xhci_xfer.c", "src\xhci\xhci_ring.c", "src\xhci\xhci_tol.c")
$XhciTests += "test_xhci_isowrap"
$Tests["test_xhci_isoevent"] = @($Tests["test_xhci_adapt"] | Where-Object {
    $_ -ne "tests\host\test_xhci_adapt.c"
}) + @("tests\host\test_xhci_isoevent.c")
$Defines["test_xhci_isoevent"] = @($Defines["test_xhci_adapt"])
$XhciTests += "test_xhci_isoevent"
# The isochronous event-loss fence through a cancel, a stop, a reset and a
# restart (design record 0063, section 14.5): the test includes xhci_evt.c,
# xhci_init.c, xhci_devev.c and xhci_xferio.c, the engine and pipe units
# linked.
$Tests["test_xhci_fencestop"] = @("tests\host\test_xhci_fencestop.c",
    "src\xhci\xhci_xfer.c", "src\xhci\xhci_ring.c", "src\xhci\xhci_tol.c",
    "src\xhci\xhci_xpipe.c", "src\xhci\xhci_stream.c", "src\xhci\xhci_devcall.c",
    "src\xhci\xhci_pipe.c", "src\xhci\xhci_mem.c", "src\xhci\xhci_ctx.c",
    "src\xhci\xhci_own.c", "src\xhci\xhci_caps.c", "src\xhci\xhci_port.c",
    "tests\host\fencestop_rest.c")
$Defines["test_xhci_fencestop"] = @("XHCI_HOST_TEST")
$XhciTests += "test_xhci_fencestop"
$Tests["test_xhci_isoerdp"] = @($Tests["test_xhci_fencestop"] | Where-Object {
    $_ -ne "tests\host\test_xhci_fencestop.c"
}) + @("tests\host\test_xhci_isoerdp.c")
$Defines["test_xhci_isoerdp"] = @($Defines["test_xhci_fencestop"])
$XhciTests += "test_xhci_isoerdp"
# Design record 0071's members of the same unit (section 3): the test
# includes it, on the fake host through the front, the configuration's
# functions and the cycle its fakes, the descriptor's walk and the endpoint
# rules xhci_pipe.c's.
$Tests["test_xadapt_bot"] = $Tests["test_xhci_adapt"].Clone()
$Tests["test_xadapt_bot"][0] = "tests\host\test_xadapt_bot.c"
$Defines["test_xadapt_bot"] = $Defines["test_xhci_adapt"]
$XhciTests += @("test_xadapt_bot")
$Tests["test_xadapt_pipes"] = @("tests\host\test_xadapt_pipes.c", "tests\host\fakehost.c", "src\common\rdcufront.c", "src\xhci\xhci_pipe.c")
$Defines["test_xadapt_pipes"] = @("RDCU_ON_CONTRACT")
$XhciTests += @("test_xadapt_pipes")

# A streams endpoint end to end (design record 0123): every file of src\xhci
# and the units of src\common the image's third link takes (build-usb.ps1),
# none stubbed, on the fake host, against the controller model of
# tests\host\xhci_model.c.
$Tests["test_xhci_streams_e2e"] = @("tests\host\test_xhci_streams_e2e.c", "tests\host\xhci_model.c",
    "tests\host\fakehost.c", "tests\compile\xhci_image.c", "src\common\rdcufront.c", "src\common\rdcukept.c",
    "src\common\usblogw.c", "src\common\usblogx.c", "src\common\rdcupsw.c") +
    @(Get-ChildItem -LiteralPath (Join-Path $Root "src\xhci") -Filter "*.c" | Sort-Object Name |
        ForEach-Object { "src\xhci\$($_.Name)" })
$Defines["test_xhci_streams_e2e"] = @("RDCU_ON_CONTRACT", "FH_DMA_MAX=256")
$XhciTests += "test_xhci_streams_e2e"

# The xHCI core's device layer (src\xhci\xhci_devev.c, moved from the bus
# driver's rdcu_hcd_dev.c) on a fake host and a model pipe, queue and ring:
# the test includes the unit and links the transfer engine, the rings, the
# tolerance rules, the pipe's packet rules, the streams' and the layer's own
# sum (xhci_devcall.c); every other call it makes is a fake in the test.
$Tests["test_xhci_devev"] = @("tests\host\test_xhci_devev.c", "src\xhci\xhci_xfer.c", "src\xhci\xhci_ring.c", "src\xhci\xhci_tol.c", "src\xhci\xhci_xpipe.c", "src\xhci\xhci_stream.c", "src\xhci\xhci_devcall.c")
$XhciTests += @("test_xhci_devev")
# Selective suspend's edge in that layer (src\xhci\xhci_suspedge.c, built only
# with XHCI_SUSP): the test includes the unit with the switch defined and
# links the rings, the transfer engine and the suspend's pure rules; the
# executor's two entries are the test's fakes.
$Tests["test_xhci_suspedge"] = @("tests\host\test_xhci_suspedge.c", "src\xhci\xhci_xfer.c", "src\xhci\xhci_ring.c", "src\xhci\xhci_tol.c", "src\xhci\xhci_xpipe.c", "src\xhci\xhci_susp.c")
$Defines["test_xhci_suspedge"] = @("XHCI_SUSP")
$Tests["test_xhci_suspctl"] = @("tests\host\test_xhci_suspctl.c", "src\xhci\xhci_susp.c", "src\xhci\xhci_core.c",
    "src\xhci\xhci_func.c", "src\xhci\xhci_mem.c", "src\xhci\xhci_ring.c",
    "src\xhci\xhci_port.c", "src\xhci\xhci_link.c", "src\xhci\xhci_sshub.c",
    "src\xhci\xhci_xpipe.c", "src\xhci\xhci_tol.c", "src\xhci\xhci_caps.c",
    "src\xhci\xhci_stream.c", "src\xhci\xhci_hub.c", "src\xhci\xhci_quirk.c")
$XhciTests += @("test_xhci_suspedge", "test_xhci_suspctl")

# The VxD helpers (design record 0035, section 9) link the assembled switch.
$vxdTests = @("test_vxd_pump", "test_vxd_defer", "test_vxd_vmm", "test_vxd_switch", "test_vxd_heap", "test_vxd_exec",
    "test_vxd_clock", "test_vxd_pci", "test_vxd_log")
$bad = $false
New-Item -ItemType Directory -Force -Path $Out | Out-Null

$PythonTests = [ordered]@{
    "test_xhci_packetalign_mutations" = @("tests\test-xhci-packetalign-mutations.py")
    "test_xhci_isoqueue_mutations" = @("tests\test-xhci-isoqueue-mutations.py")
    "test_xhci_doorbell_mutations" = @("tests\test-xhci-doorbell-mutations.py")
    "test_queue_shared_mutations" = @("tests\test-queue-shared-mutations.py")
    "test_queue_ohci_mutations" = @("tests\test-queue-ohci-mutations.py")
    "test_queue_uhci_mutations" = @("tests\test-queue-uhci-mutations.py")
    "test_queue_ehci_mutations" = @("tests\test-queue-ehci-mutations.py")
    "test_heap_mutations" = @("tests\test-heap-mutations.py")
    "test_held_mutations" = @("tests\test-held-mutations.py")
    "test_xhci_streams_state_mutations" = @("tests\test-xhci-streams-state-mutations.py")
    "test_xhci_streams_e2e_mutations" = @("tests\test-xhci-streams-e2e-mutations.py")
    # The interim seam's altered copies take over an hour to judge, so a run
    # here only holds their anchors to the tree; the scripts judge them.
    "test_common_seam_anchors" = @("tests\test-common-seam-mutations.py", "--anchors")
    "test_uhci_seam_anchors" = @("tests\test-uhci-seam-mutations.py", "--anchors")
    "test_ohci_seam_anchors" = @("tests\test-ohci-seam-mutations.py", "--anchors")
    "test_ehcia_seam_anchors" = @("tests\test-ehcia-seam-mutations.py", "--anchors")
    "test_ehcib_seam_anchors" = @("tests\test-ehcib-seam-mutations.py", "--anchors")
    "test_dos_units" = @("tests\test-dos-units.py", "--out", (Resolve-Path -LiteralPath $Out).Path) +
        @($DosKit | ForEach-Object { "--kit"; $_ })
    "test_vxd_pin" = @("tests\test-vxd-pin.py")
}
if (!$WarningFixture) {
    foreach ($name in $PythonTests.Keys) {
        if ($Suite.Count -ne 0 -and $name -notin $Suite) { continue }
        $python = Get-Command python -ErrorAction SilentlyContinue
        if (!$python) { throw "Python is required for $name" }
        $pythonArgs = @($PythonTests[$name])
        $pythonArgs[0] = Join-Path $Root $pythonArgs[0]
        & $python.Source -B @pythonArgs
        $rc = $LASTEXITCODE
        Write-Host "$name exit $rc"
        if ($rc -ne 0) { $bad = $true }
    }
    if ($Suite.Count -ne 0 -and @($Suite | Where-Object { $_ -notin $PythonTests.Keys }).Count -eq 0) {
        exit [int]$bad
    }
}

# These fixtures link the actual wait tick without linking the adapter.
$waitTickTests = @("test_xhci_ctl", "test_xhci_ep0ctl", "test_xhci_enumctl", "test_x98_enumport", "test_x98_speedroot")
function New-WaitTickSource([string]$Path) {
    $adaptSource = [IO.File]::ReadAllText((Join-Path $Root "src\xhci\xhci_adapt.c")).Replace("`r`n", "`n")
    $waitTick = [regex]::Match($adaptSource, '(?ms)^VOID HcdIoWaitTick\(struct _HCD_CONTROLLER \*hc\)\n\{.*?^\}')
    if (!$waitTick.Success) { throw "xHCI wait tick: expected HcdIoWaitTick's definition" }
    $source = "#include ""xhci_xferio.h""`r`n#include ""rdcuhost.h""`r`n#include ""rdcuxhc.h""`r`n" +
        $waitTick.Value.Replace("`n", "`r`n") + "`r`n"
    [IO.File]::WriteAllText($Path, $source, [Text.Encoding]::ASCII)
}

function Build-HostTestSwitch([string]$ObjDir, [string]$SwitchObject) {
    if (-not $env:RDCU_NASM -or -not (Test-Path -LiteralPath $env:RDCU_NASM)) {
        Write-Host "vxd: RDCU_NASM does not name nasm.exe: the VxD helpers' tests cannot be built"
        return $false
    }
    # Each output made fresh: what an earlier run left is removed first, and the
    # generator's and the assembler's exit codes are the verdict, with the new
    # file required, so that a stale object cannot stand in for a failure.
    $py = (Get-Command python -ErrorAction SilentlyContinue)
    $inc = Join-Path $ObjDir "vxdsvc.inc"
    foreach ($old in @($inc, $SwitchObject)) { if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Force } }
    $ErrorActionPreference = "Continue"
    $genRc = 1
    $asmRc = 1
    if ($null -ne $py) {
        & $py.Source -B (Join-Path $Root "scripts\vxdh-services.py") gen $inc *> (Join-Path $ObjDir "vxdsvc.log")
        $genRc = $LASTEXITCODE
    }
    if ($genRc -eq 0 -and (Test-Path -LiteralPath $inc)) {
        # Keep the assembled stamp input stable across runs.
        & $env:RDCU_NASM --reproducible -f win32 "-I$ObjDir\" -o $SwitchObject (Join-Path $Root "hostlib\vxd\rdcvswt.asm") 2>&1 |
            ForEach-Object { $_.ToString() } | Out-File -Encoding ASCII -LiteralPath (Join-Path $ObjDir "rdcvswt.log")
        $asmRc = $LASTEXITCODE
    }
    $ErrorActionPreference = "Stop"
    $asmWarnings = @()
    if ($genRc -eq 0 -and (Test-Path -LiteralPath $inc)) {
        $asmWarnings = @(Get-BuildWarnings (Join-Path $ObjDir "rdcvswt.log"))
    }
    if ($genRc -ne 0 -or $asmRc -ne 0 -or $asmWarnings.Count -ne 0 -or -not (Test-Path -LiteralPath $SwitchObject)) {
        Write-Host "vxd: hostlib\vxd\rdcvswt.asm build failed (the placeholder include exit $genRc, NASM exit $asmRc, $($asmWarnings.Count) build warnings)"
        foreach ($l in @("vxdsvc.log", "rdcvswt.log")) {
            $lp = Join-Path $ObjDir $l
            if (Test-Path -LiteralPath $lp) { Get-Content -LiteralPath $lp | ForEach-Object { Write-Host "   $_" } }
        }
        return $false
    }
    return $true
}

if ($WarningFixture) {
    $Tests = @{ "warning_fixture" = @("tests\fixtures\host-build-warning.c") }
    $vxdTests = @()
} else {
    foreach ($t in $vxdTests) {
        $Tests[$t] = @("tests\host\$t.c")
    }
    $Tests["test_tbt_park"] = @("tests\host\test_tbt_park.c") + $tierA
    $Defines["test_tbt_park"] = @("XHCI_HOST_TEST")
    $vxdTests += "test_tbt_park"
}

# Isolated init fixtures use the production wait counter with a modeled host.
foreach ($t in @("test_cmd", "test_xhci_zero64", "test_xhci_legctl", "test_xhci_legctl_trace",
                 "test_xhci_fwhalt", "test_xhci_quirk96", "test_xhci_isopub")) {
    $Tests[$t] += "src\xhci\xhci_core.c"
    if ($t -ne "test_xhci_isopub") {
        $Tests[$t] += "tests\host\xhci_init_host_fake.c"
    }
}

# The suites that run the work's own wait for a command.
foreach ($t in @("test_xhci_ep0ctl", "test_xhci_enumctl", "test_x98_enumport", "test_x98_speedroot")) {
    $Tests[$t] += "src\xhci\xhci_cmdtimer.c"
}

# The small suites with a modeled reset sink.
foreach ($t in @("test_cmd", "test_xhci_zero64", "test_xhci_legctl", "test_xhci_legctl_trace",
                 "test_xhci_fwhalt", "test_xhci_quirk96", "test_xhci_ep0ctl",
                 "test_x98_enumport", "test_x98_speedroot", "test_x98_cmdage")) {
    $Tests[$t] += "tests\host\xhci_cmdreset_fake.c"
}
foreach ($name in $Suite) {
    if (!$Tests.Contains($name) -and ($WarningFixture -or $name -notin $PythonTests.Keys)) {
        throw "Unknown host suite: $name"
    }
}
foreach ($c in $Compiler) {
    $dir = Join-Path $Out $c
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    $oldPath = $env:PATH
    $oldInc = $env:INCLUDE
    $oldLib = $env:LIB
    try {
        if ($c -eq "msvc6") {
            if (-not $env:RDCU_MSVC6) { Write-Host "msvc6: RDCU_MSVC6 not set"; $bad = $true; continue }
            $m = $env:RDCU_MSVC6
            $env:PATH = "$m\VC98\BIN;$m\Common\MSDev98\Bin;$oldPath"
            $env:INCLUDE = "$m\VC98\INCLUDE"
            $env:LIB = "$m\VC98\LIB"
            $kitDirs = @("$m\VC98\BIN", "$m\Common\MSDev98\Bin")
        } else {
            if (-not $env:WATCOM) { Write-Host "ow: WATCOM not set"; $bad = $true; continue }
            $bin = Join-Path $env:WATCOM "binnt64"
            if (-not (Test-Path -LiteralPath (Join-Path $bin "wcl386.exe"))) { $bin = Join-Path $env:WATCOM "binnt" }
            $env:PATH = "$bin;$oldPath"
            $env:INCLUDE = "$($env:WATCOM)\h;$($env:WATCOM)\h\nt"
            $env:LIB = ""
            $kitDirs = @($bin)
        }
        foreach ($t in $Tests.Keys) {
            if ($Suite.Count -ne 0 -and $t -notin $Suite) { continue }
            $exe = Join-Path $dir "$t.exe"
            $log = Join-Path $dir "$t.build.log"
            $srcs = @($Tests[$t] | ForEach-Object { if ([IO.Path]::IsPathRooted($_)) { $_ } else { Join-Path $Root $_ } })
            # Every image, including a suite copied and altered by a check,
            # enters through the same process-local crash-dialog policy.
            $srcs += Join-Path $Root "tests\host\testmain.c"
            $defs = @()
            if ($Defines.ContainsKey($t)) { $defs = @($Defines[$t]) }
            $defs += @("main=RdcuTestMain", "RDCU_TEST_WRAPPED")
            if ($t -in @("test_xhci_devev", "test_xhci_suspedge")) { $defs += "RDCU_TEST_MAIN_ARGS" }
            $incs = @("$Root\src\include", "$Root\tests\host")
            if ($XhciTests -contains $t) {
                $incs = @($XhciIncs | ForEach-Object { Join-Path $Root $_ }) + @("$Root\src\include") +
                    @($XhciIncsAfter | ForEach-Object { Join-Path $Root $_ }) + @("$Root\tests\host")
            }
            $objDir = Join-Path $dir $t
            $owner = $null
            $imageLock = Enter-TestLock $exe -Holder ([ref]$owner)
            if ($null -eq $imageLock) {
                if (-not $owner) { $owner = "holder PID unavailable" }
                throw "$exe is locked ($exe.lock, $owner)"
            }
            try {
                New-Item -ItemType Directory -Force -Path $objDir | Out-Null
                if ($t -in $waitTickTests) {
                    $waitTickFile = Join-Path $objDir "xhci_waittick.c"
                    New-WaitTickSource $waitTickFile
                    $srcs += $waitTickFile
                }
                if ($t -in $vxdTests) {
                    $swtObj = Join-Path $objDir "rdcvswt.obj"
                    if (-not (Build-HostTestSwitch $objDir $swtObj)) {
                        $bad = $true
                        continue
                    }
                    $srcs += $swtObj
                }
                # Check only logs captured by this version of the runner.
                $stampInputs = $srcs + $PSCommandPath
                $since = [DateTime]::UtcNow
                $built = 0
                Push-Location -LiteralPath $objDir -ErrorAction Stop
                try {
                    if ($c -eq "msvc6") {
                        $dflags = @($defs | ForEach-Object { "-D$_" })
                        $stamp = Get-TestStamp "cl.exe" ($stampInputs + $HostTestManifestInputs) $incs "-nologo -W3 $($dflags -join ' ') -Fe$exe -Fo$objDir\" -ToolDirs $kitDirs -WorkDir $objDir
                        $reuse = Test-TestReuse $exe $stamp $log -Rebuild:$Rebuild
                        $iflags = @($incs | ForEach-Object { "-I$_" })
                        if (-not $reuse) {
                            # Log native stderr as text so PowerShell cannot wrap diagnostics.
                            $ErrorActionPreference = "Continue"
                            Invoke-HostTestCl $exe -nologo -W3 @dflags @iflags "-Fe$exe" "-Fo$objDir\" @srcs 2>&1 |
                                ForEach-Object { $_.ToString() } | Out-File -Encoding ASCII -LiteralPath $log
                            $built = $LASTEXITCODE
                        }
                    } else {
                        $dflags = @($defs | ForEach-Object { "-d$_" })
                        $stamp = Get-TestStamp "wcl386.exe" ($stampInputs + $HostTestManifestInputs) $incs "-zq -w3 -bt=nt $($dflags -join ' ') -fe=$exe -fo=$objDir\" -ToolDirs $kitDirs -WorkDir $objDir
                        $reuse = Test-TestReuse $exe $stamp $log -Rebuild:$Rebuild
                        $iflags = @($incs | ForEach-Object { "-i=$_" })
                        if (-not $reuse) {
                            # Log native stderr as text so PowerShell cannot wrap diagnostics.
                            $ErrorActionPreference = "Continue"
                            Invoke-HostTestWcl $exe -zq -w3 -bt=nt @dflags @iflags "-fe=$exe" "-fo=$objDir\" @srcs 2>&1 |
                                ForEach-Object { $_.ToString() } | Out-File -Encoding ASCII -LiteralPath $log
                            $built = $LASTEXITCODE
                        }
                    }
                } finally {
                    Pop-Location
                }
                $ErrorActionPreference = "Stop"
                $warn = @(Get-BuildWarnings $log)
                if ($warn.Count -ne 0) {
                    Write-Host "$c $t`: BUILD FAILED ($($warn.Count) build warnings)"
                    $warn | ForEach-Object { Write-Host "   $_" }
                    Set-TestStamp $exe $stamp $since 1 $log
                    $bad = $true
                    continue
                }
                # The stamp, written only when this build made the image. An
                # image this build did not make (a failed build that could not
                # replace an older one) is a failed build.
                if (-not $reuse) { Set-TestStamp $exe $stamp $since $built $log }
                if (-not $reuse -and -not (Test-TestBuilt $exe $since $built)) {
                    Write-Host "$c $t`: BUILD FAILED"
                    Get-Content -LiteralPath $log | Select-Object -First 15 | ForEach-Object { Write-Host "   $_" }
                    $bad = $true
                    continue
                }
                $run = Invoke-TestProgram $exe $TestTimeout
                $outText = $run.Lines
                $rc = $run.Code
                $timedOut = $run.TimedOut
            } finally {
                $ErrorActionPreference = "Stop"
                $imageLock.Dispose()
            }
            $outText | ForEach-Object { Write-Host "   $_" }
            if ($timedOut) {
                Write-Host ("{0} {1}: FAILED, timed out after {2} s and killed, {3} build warnings" -f $c, $t, $TestTimeout, $warn.Count)
            } else {
                Write-Host ("{0} {1}: exit {2}, {3} build warnings" -f $c, $t, $rc, $warn.Count)
            }
            if ($rc -ne 0) { $bad = $true }
        }
    } finally {
        $env:PATH = $oldPath
        $env:INCLUDE = $oldInc
        $env:LIB = $oldLib
    }
}
if ($bad) { exit 1 }
exit 0
