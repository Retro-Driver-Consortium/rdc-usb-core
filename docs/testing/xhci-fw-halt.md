# The xHCI core's time for the firmware after the start's halt (design record 0071, section 5)

Host-only so far: a guest shows it on SeaBIOS, whose xHCI driver polls its own event ring from the timer interrupt (record 0013, section 1), and on every start of a Windows host, which waits 220 ms more per xHCI; both are read in the final round (rdc-usb-dos's record 0037, section 5; rdc-usb-windows's record 0060, section 17.6), not here.

## What was run

- `tests/host/test_xhci_fwhalt.c` built with GCC under WSL (`-m32`, `XHCI_HOST_TEST`, the include folders and the files `scripts/test-usb.ps1` gives it, which are `test_cmd`'s): 88 checks, 0 failures. The model: the BAR's operational registers, a clock of milliseconds advanced by the start's sleeps (`XhciDelayMs`) and by its bounded register waits (`XhciWaitForBits`, a reading each millisecond up to the bound), a timer interrupt every 55 ms, and a firmware whose ring holds three events when the controller halts, one taken at each tick while the controller is halted (and one taken and one more written at each tick while it runs). It calls `XhciInitController` directly, as `test_xhci_zero64.c` does, not through `RdcuCoreXhci`. Its cases, a start given resources:
  - found running, halted by the start, at four phases of the tick: 220 ms from HCHalted to the reset in 22 sleeps of 10 ms, at least three ticks with the controller halted, the firmware's ring empty at the reset;
  - found halted, and a halt that comes 20 ms after Run/Stop is cleared: the same;
  - a halt that never comes: refused at the halt, no wait, no reset;
  - Run/Stop set again by the firmware during the wait, with HCHalted clearing and before it clears, and HCHalted clearing with Run/Stop clear: each refused at the halt's step after the whole wait, no reset written, the controller published as possibly running again (`XHCI_EXT_FLAG_HW_RUNNING`) for the failed start's stop;
  - the controller reading all ones from a tick in the wait, USBCMD alone and USBSTS alone reading all ones after it, and the controller reading all ones from the start's first operational read: refused, no reset;
  - the contract's cancel word set before the wait, after the seventh sleep and after the last, and the firmware restarting the controller before a cancel after the seventh sleep and after the last: refused at the halt's step, no sleep after the cancel, no reset, the controller published as possibly running (`XHCI_EXT_FLAG_HW_RUNNING`), the flag the failed start's stop reads before it halts and fences (the stop itself is not run here).
  
  And with no resources: a resume's reinitialization and the in-place recovery's (below PASSIVE level), each reaching the reset with no wait before it.
- The same suite against `src/` of `84303547`, the parent: 88 checks, 64 failures.
- Thirteen altered copies of `src/xhci/xhci_init.c`, each built into the suite in the place of the file, each failing it: the wait before the halt; 150 ms; no reads after the wait; HCHalted not read after it; Run/Stop not read after it; all ones not refused; the wait only when found running; the wait on a resume too; the running controller not published again; a cancel not publishing it; no cancel check in the loop; none after it; a sleep step of 20 ms.
- `tests/host/test_xhci_zero64.c` (265 checks) and `tests/xhci98/test_cmd.c` (1156 checks), which include the same `xhci_init.c` and start it with no resources, each given the cancel word's stand-in: 0 failures each.
- `scripts/arrival/strip_compare.py` with xHCI98's repository as the source: 107 files and, with `tests-xhci98.json`, 60 files, 0 differences each, the two regions of record 0069 in `xhci_init.c` and the stand-ins' region of `test_cmd.c` carrying the new text. `scripts/refresh-arrival-sha.ps1 -Lane xpipes1`: the rows of `xhci_init.c` and `test_cmd.c` refreshed into the branch's fragments.

## Not run

Controller Not Ready: the wait for the firmware does not inspect it; the reset logic (`xhciReset`) waits for it before HCRST and after it, and the suite has no case for it. MSVC 6.0 and Open Watcom 2 builds of the suites (the batch's whole build runs both); a start through `RdcuCoreXhci` (the adapter's start calls `XhciCtlStart`, which gives `XhciInitController` its resources, `xhci_ctl.c` 1092: read, not run here); the object comparison; any guest.
