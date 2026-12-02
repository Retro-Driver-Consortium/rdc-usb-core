# xHCI command age and abort recovery

Build-host reading for [design record 0099](../design/0099-xhci-command-age-off-thread.md)
at core commit `b699da27`.

The regression suites at `61e0760d` compiled without warnings on MSVC 6.0
and Open Watcom 2. On each toolchain, the command-engine suite reported
seven failures in abort restamping and invalid MFINDEX admission, the
tolerance-timer suite reported one missing age callback, the waiter suite
reported seventeen failures in abort-window timing and late verdicts, and
the QEMU injection suite reported one failure to dispatch code 46.

The implementation was exercised on the build host with modeled registers,
events, clocks and host services:

- `test_cmd`, `test_x98_cmdage` and `test_xhci_ctltimers` cover both age
  crossings, age admission, MFINDEX resynchronization, watchdog and event
  restamping, a waiter abort under accelerated age, an admitted startup
  command, and the deferred callback order.
- `test_xhci_enumctl` and `test_xhci_ep0ctl` cover nominal and absolute
  expiry, wrap and coarse clocks, late scheduling, moving and stale rungs,
  the original deadline for a joined abort, clean and kept verdicts,
  ordinary-command wakes, and genuine loss versus invalidation.
- `test_xhci_reset` covers reset arbitration when Ring Stopped, own
  completion, clean abort, route leave or lifetime changes reach the commit
  first. It also covers the saved reason and place for left-command debt,
  settlement, and age or watchdog recovery while the debt stands.
- `test_xhci_ctl` and `test_xhci_adapt` cover timer rundown and confirm
  that the command gate is closed at the Run/Stop write. `test_xhci_testctl`
  covers injection dispatch, a bulk Stop Endpoint with mute set, a
  previously armed callback, a muted re-arm, CLEAR, and matching withheld
  command addresses.

The full repository host runner, `scripts/test-usb.ps1 -Rebuild`, completed
159 runs each on MSVC 6.0 and Open Watcom 2, with zero build warnings and zero
test failures. `tests/xhci98/run-host-tests.cmd` completed 55 runs including
two on the WDK 7.1 amd64 compiler, with zero build warnings and zero test
failures. `scripts/build-usb.ps1` compiled and linked on the NT 4.0,
Windows 2000, WDK 7.1 amd64 and Open Watcom toolchains, with zero build
warnings and zero unresolved names outside the contract. Ten changed
QEMU-flavour units compiled with MSVC 6.0 with zero warnings. The 491
production objects carried none of the QEMU mute or abort-hook symbols
present in the QEMU objects.

The host fixtures exercise deferred delivery and the command engine in
separate suites. A busy-slot or BOT probe overlap and mute clearing through
exclusive start and in-place recovery have no end-to-end reading.

The Windows XP and Windows 7 x64 x98sim-inject results are recorded
under [Emulator guest readings](#emulator-guest-readings).

## Follow-up checks

The regressions were run before their corresponding fixes on MSVC 6.0
and Open Watcom 2. On each compiler the command engine had four failed
checks for HCH and unreadable USBSTS, the waiter had three for refused
reset handoffs, the reset service had two for a waiter joining during
an age reset handoff, and the adapter had one for taking the controller
lock during host halt. These runs had zero build warnings.

At core commit `c50732da` the deferred clock rejects halted and unreadable
status and resynchronizes after unreadable MFINDEX. The host suites also
exercise the first admitted age sample, CA with valid CRR, expiry at a
wrapped waiter deadline, a late verdict after reset refusal, and a
waiter joining before age-reset commit. The adapter fixture checks that
an outstanding command turn leaves halt unproven after a one-millisecond
drain bound, with no controller-lock acquisition or USBCMD write and
one DMA keep notice.

`scripts/test-usb.ps1 -Rebuild` passed 159 runs per compiler on MSVC
6.0 and Open Watcom 2. `tests/xhci98/run-host-tests.cmd` passed 55
runs, including two on WDK 7.1 amd64. `scripts/build-usb.ps1` compiled
and linked on the NT 4.0, Windows 2000, WDK 7.1 amd64 and Open Watcom
toolchains with zero unresolved names outside the contract. The ten
QEMU-flavour units compiled with MSVC 6.0. All of these runs had zero
build warnings. The text, roadmap and arrival hash checks passed.

## Emulator guest readings

The qemu-flavour component build in `build/PKG-SHA256.txt` used
rdc-usb-windows `bc5d50d081dd28f417eaa295a6441168819c94f1`,
rdc-usb-core `42dfe0158a8f326bd67bb96dba2f651b871fa1a4` and
rdc-usb-function-drivers `77914edfee8af17e9bb91f8502647b145bd1f4f6`.
The core contains record 0099 before its rebase onto core 0.1.2.0
(`d7880a3b6da085da70f50e25bc60cfd1015cde3e`). The rebased head
`86fcd8ce5a3c255d0e6af228dfc45e7fb403e0fa` was not itself built
into a guest package. Record 0099's code is the same after the rebase.
The diff between the two heads under `src/` matches record 0100's
hub and link recovery change exactly. Its only files are
`src/xhci/xhci_core.h`, `src/xhci/xhci_enumctl.c`,
`src/xhci/xhci_hubctl.c`, `src/xhci/xhci_hubctl.h`,
`src/xhci/xhci_sshubctl.c` and `src/xhci/xhci_sshubctl.h`.

All six outer logs record these SHA-256 values for the candidate
package and the QEMU x98sim-inject emulator. The driver hashes identify
the package files. The guests did not separately hash the loaded drivers.

| File | SHA-256 |
|---|---|
| `PACKAGE.TXT` | `0ceb454043e25b3b16f617bc6e17e5f98e6261869471426b2b0f5b46c8c66987` |
| `nt-x86/rdcuxhci.sys` and `98-me/rdcuxhci.sys` | `95bcfd40af222ab83309004eaff922be3c2b7621e7112bc8ed778cb599805f6a` |
| `nt-x64/rdcuxhci.sys` | `894e7e93153953c68cec0d7210531b49465f5d8363a3e18bb11c7cfec05796c5` |
| `qemu-system-x86_64.exe` | `874e126c777224a2badd0918dae642a43450b88400756a1ce3fa876b9922afac` |
| `bin-g1-sha.txt` | `a6d7d61f0f92de9717ce01e3a72df9b3e07804a2a243d6e2de838c6894e45355` |

Windows XP and Windows 7 x64 each ran one reading per leg. The outer
logs `cmdladder-g1b.cmdladder.cmdladder-<guest>-<leg>-r1.log` under
`rig/logs/` give the following rig verdicts and intervals. The guest
keys are `xp` and `764`, respectively.

| Guest | Leg | Verdict | Hold to CA | CA to reset | Reset reason |
|---|---|---|---|---|---|
| XP | `x2ageab` | PASS | 10.9 s | 0.0 s | `CMD_KEPT` |
| XP | `x2agers` | PASS | 11.4 s | 10.4 s | `HEALTH` |
| XP | `x2waiter` | PASS | 20.3 s | 15.1 s | `CMD_NO_VERDICT` |
| Windows 7 x64 | `x2ageab` | PASS | 10.3 s | 0.0 s | `CMD_KEPT` |
| Windows 7 x64 | `x2agers` | PASS | 11.5 s | 10.4 s | `HEALTH` |
| Windows 7 x64 | `x2waiter` | PASS | 20.3 s | 15.0 s | `CMD_NO_VERDICT` |

An independent reading of the raw traces and driver rings found that
the command and reset sequences fit record 0099 for the settings used.

- The four age legs used T = 60 s, MFINDEX at 8x and
  `RdcUsbDeviceIsolation = 1`. The emulated controller was listed
  and isolation applied (`tol.isolate=00000103`). In `x2ageab`,
  age-origin CA released the held Stop Endpoint, followed by Ring
  Stopped and one `CMD_KEPT` reset, as specified for Stop Endpoint.
  CA release and reset landed in the same sample. In `x2agers`,
  the emulator ignored one age-origin CA and one `HEALTH` reset
  followed. The trace alone puts the two rungs about 10.9 s apart.
  The rig's 10.4 s mixes a later counter sample for CA with the reset
  trace sample. The hold-to-CA trace intervals for the four age legs
  were 10.84 to 10.96 s.
- Both `x2waiter` legs used isolation setting 2 and T = 5 s,
  with the watchdog muted, MFINDEX frozen and abort held. With
  the watchdog muted, T did not time a watchdog rung. It still
  set the waiter's nominal deadline. The trace shows one ignored
  waiter-origin CA about 21 s after the hold, then one
  `CMD_NO_VERDICT` reset about 36 s after the hold. The driver
  ring shows `cmd.wait.abort` and give-up with no age or watchdog
  rung. The planned 60 s variant (76 s to CA and 91 s to reset)
  and the clean-release waiter case were not read.

The rig checks the command tags, origin and reset reason but does not
validate the value of `cmd.abort.at`. Age timing comes from host polls.
The captures do not establish the individual MFINDEX increments, rule
out an age-sample gap of a scaled lap, show frame-axis reconstruction
or identify the age call site. The waiter trace shows the held Stop and
the CA write. It cannot establish whether the driver had a matching
`HeldPA` or count its muted watchdog arms.

All six traces showed re-enumeration after recovery. The guest copy and
compare checks passed before and after recovery, and the final disk
image contained the expected bytes. The after-recovery check used the
same file name and bytes as the before-recovery check, so fresh
post-recovery storage reads and writes remain unproven.

The pre-fix package `pkg-old` (core `a11ef73e`) ran one Windows XP
control for each age leg on the same emulator. Both logs
(`cmdladder-ctl2.cmdladder.cmdladder-xp-<leg>-oldctl-r2.log`)
reported FAIL with "the watchdog acted (wd_abort)". Those legs
distinguished the fix from the pre-fix watchdog path.

These emulator readings close the first-release guest exit under
roadmap questions 420 and 491 (maintainers). No real hardware was
read. No Windows 98 SE/ME guest was read because xHCI is unsupported
there. Ordinary-rate MFINDEX precedence between the waiter and the
age step and hosts other than Windows WDM were outside these readings.
