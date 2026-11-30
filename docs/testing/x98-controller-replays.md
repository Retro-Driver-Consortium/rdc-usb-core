# Host replays of controller causes from xHCI98 issues

Tests only, under the light process used by `x98-regressions.md`: no core or
contract change. The source of the observations is xHCI98 3.6.0.0,
https://github.com/yeokm1/xhci98, commit
`044021d0178de83f8c6b0818bc3aa1ecc10cc2f5`, `docs/issues/`.
The issue filenames and register values are named beside the cases. The
older controllers replay the cause with their own register encodings;
their values are analogues, not claimed xHCI captures.

## Cases and boundaries

| Suite | Cases | Checks per build |
|---|---|---|
| `test_x98_resetorder` | Issue 12: `hcdCfgReset`, Halted bulk IN endpoint, with and without a TT; Reset Endpoint with TSP 0, TT clear if needed, device CLEAR_FEATURE, dequeue, resume. A stalled clear returns STALL_PID, keeps the pipe paused and the device half owed; a retry on Stopped finishes without another Reset Endpoint | 50 |
| `test_x98_speedroot` | Issue 11: E460 capabilities from `test_replay_e460`, PORTSC `00001203`, through the enumeration reset action and into its machine. Raw ID 4 retained, SuperSpeed passed to enumeration, fallback source and 5 Gb/s rate notes. An injected final Enable Slot refusal then produces the failure-cause and end notes | 12 |
| `test_x98_speedhub` | Issue 13: VL805 DW2 `10060101`, HS-only PSI `01E00023`, USB3 PSI `00050134`, from `test_replay_vl805`; FS and LS child placement behind the integrated hub, with fallback enabled and disabled. Raw ID, route, fallback provenance, placement/failure notes and counters | 34 |
| `test_x98_ehci` | Issue 6: FS after reset and LS at K line status go to the companion, without a High Speed result. Issue 12: pending completed qTD collected exactly once without an ISR, line mode enabled. Issue 2 analogue: unanswered async-advance doorbell returns at 20 ms, retains the queue and page-backed transfer until a proven stop | 39 |
| `test_x98_uhci` | Issue 6: FS and LS root devices enumerated and addressed at their true speeds, carried into the TD. Issue 12: each interrupt transfer collected once without an ISR, line mode enabled | 28 |
| `test_x98_ohci` | Issue 6: FS and LS root devices enumerated and addressed at their true speeds, carried into the ED. Issue 12: each WDH done queue held at first sight and 35 ms, collected at 36 ms without an ISR and exactly once, line mode enabled | 34 |

The three older-controller suites reuse the register and schedule models of
`test_ehci_ct.c`, `test_uhci_ct.c` and `test_ohci_ctm.c`, including their
contract fake host, with the original entry points renamed and not run.
`test_x98_speedhub` uses the hub suite's fake and an optional note observer;
the original suite leaves it null. The two other xHCI suites include their
core units and count any call outside the dependencies their cases model.
The TT clear in the reset-order suite is a recorded call to the fake hub
service; the actual hub request's encoding remains the hub suite's case.
The speed suites cover reset and placement, not a complete descriptor-to-PDO
enumeration. The injected Enable Slot refusal is not an E460 capture.

## Builds and readings

All six suites are registered in `scripts/test-usb.ps1`, with the sources,
include paths and defines of the suites whose models they reuse. The three
older cores use `RDCU_ON_CONTRACT`; the xHCI suites use the xHCI include path.
The compilers were called directly with those registrations, as in
`x98-regressions.md`: MSVC 6.0 `-nologo -W3`, Open Watcom 2
`-zq -w3 -bt=nt`, and GCC 16.1 `-m32 -std=gnu89`. Every new suite built and
ran under each compiler, with the table's counts and zero failures: 197
checks per compiler, 591 in all. Every resulting executable's PE Machine
field was checked as i386. The original `test_xhci_hubctl` also passed under
all three after the optional observer was added.

The GCC installation supplies no 32-bit runtime libraries, and the available
Linux subsystem refused access. The GCC runs therefore link the MSVC 6.0
C runtime (`LIBC.LIB`, `OLDNAMES.LIB`, `KERNEL32.LIB`), using `-nostdlib`,
`-Wl,--subsystem,console`, `-Wl,--entry,_mainCRTStartup`,
`-mno-stack-arg-probe` and `-fno-asynchronous-unwind-tables`. A scratch C unit
supplies empty `__main`, since these C suites have no constructors. This is
a GCC 32-bit code-generation reading with that runtime, not a reading of
GCC's usual 32-bit runtime. The command records retain `-w` for GCC.
Existing unused-local and unused-inline warnings occur with the other
compilers; they are not described as warning-free builds.

Twenty scratch altered copies were built with MSVC 6.0 and all twenty
executables failed with exit 1, none by a compile failure or timeout:

- Three reset cases: device clear moved before Reset Endpoint, TT clear
  omitted, and the owed-half mark forgotten.
- Four EHCI cases: FS falsely claimed High Speed, LS companion write
  omitted, IRQ-mode poll collection suppressed, and unanswered IAA falsely
  accepted without its wait.
- Three UHCI cases: LS reported Full, FS reported Low, and interrupt
  completions collected only by the ISR path.
- Three OHCI cases: LS reported Full, FS reported Low, and the enabled
  interrupt pipe's done queue held beyond its backstop.
- Three E460 cases: unlisted ID 4 refused, speed-source note omitted, and
  failure-cause note omitted.
- Four VL805 cases: FS and LS fallback each given the wrong ID, and each
  class's placement failure made silent.

The coverage test passed all 16 cases; its own scanner self-test reported
zero failures. Its first ordinary invocations could not write inside the
temporary directories Python created with restrictive permissions. A
scratch launcher gives its temporary directories inherited permissions in
the scratch area; the test and scanner themselves are unchanged.
The text check passed, the list check passed, and the source rule check
passed with its existing pending `stdarg.h` exception. `git diff --check`
was clean. These are host readings only; no guest or emulator job was run.

## Gaps

- Firmware reset in progress at takeover, issue 15 analogue: all three
  older cores start their own reset immediately. EHCI
  `src/ehci/hcehci.c:1385` writes PR without first waiting for a running
  reset; UHCI `src/uhci/hcuhci.c:548` starts with a PR write; OHCI
  `src/ohci/hcohci.c:739` starts with a PRS write. None implements the
  requested wait-and-acknowledge-before-new-reset behaviour.
- Issue 2's Low-Speed PORTSC `00020AE1`: no equivalent periodic watchdog
  for that captured state. The issue records the sweep as never shipped.
  The core's `src/xhci/xhci_link.c:75` stuck-Polling predicate excludes CCS
  set, and `src/xhci/xhci_link.c:436` applies it to a USB3 port after a
  restoring resume only. The traced connected Low-Speed state meets neither
  condition. `src/xhci/xhci_enumctl.c:4945` bounds a warm reset the driver
  itself began; that also is not the captured sequence. The existing
  `test_x98_cmdage` covers the separate command-age ladder from that issue.
- Issue 2 analogue, UHCI: `src/uhci/hcuhci.c:1231` detects unreadable status
  and reported fatal errors, but does not detect a stationary readable
  frame counter or an unexpected halt during ordinary running.
- Issue 2 analogue, OHCI: `src/ohci/hcohci.c:1888` detects unreadable status
  and reported unrecoverable errors, but does not detect a stationary
  readable frame counter or an unexpected functional-state halt.

The brief requires these absent behaviours to be reported, without core
fixes or permanently failing tests. No file under `src/` was changed.
