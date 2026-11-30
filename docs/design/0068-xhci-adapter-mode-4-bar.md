# 0068: the xHCI adapter's deferred entry and resume read the host's mode 4 bar and loss

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Its question 1418 decided under the maintainers' standing instruction, by its recommended option, not the maintainers' own choice; [an independent review] agreeing. The words in brackets stand in for a name in the instruction as given.

**What asks for it.** rdc-usb-windows's design record 0060, step W3 (the lifecycle of `rdcuxhci.sys` on the contract): two places where the adapter (`src/xhci/xhci_adapt.c`) answers as a host with mode 4's watchdog off, which `rdcuxhci.sys` is not.

- **The interrupter's re-enable.** That driver's ISR's DPC drained the event ring re-arming the interrupter unless the delivery was polled or mode 4 had barred the re-enable (its `hcdIsrDpc` before step W3: `XhciEventDpc(ext, delivery != poll && !Msg4Barred)`). The adapter's deferred entry (`xhciAdaptCtlDeferred`) re-arms every delivery that is not polled, so on that host a drain after mode 4's suspend, or after the connection was lost, enables an interrupter mode 4 holds off.
- **The resume's terminal.** That driver did not resume a controller at a terminal a resume would clear, mode 4's loss among the terminal's inputs (`rdcu_hcd_power.c`, `hcdResumeContained`). The adapter's resume (`xhciAdaptPowerResume`) passes 0 for that input, so on that host it reinitializes a controller whose mode 4 connection is lost, where the driver refused.

**Its numbers.** Record 0068 and question 1418 (from the range 1418 to 1423 set aside for this step). No contract minor: no declaration of `src/include` changes.

**Its base.** rdc-usb-core `wt/dormfix` at `d302515a` (contract 0.21), on `dev` at `9384c062`.

**What was read.** `src/xhci/xhci_adapt.c` (`xhciAdaptCtlDeferred`, `xhciAdaptCtlWork`, `xhciAdaptPowerSuspend`, `xhciAdaptPowerResume`, `xhciAdaptPowerShutdown`, `xhciAdaptReadyWhy`), `src/xhci/xhci_adapt_off.c` (mode 4's answers), `src/xhci/xhci_ctl.h` (`HcdCtlMsg4Barred`, `HcdCtlMsg4Lost`), `src/xhci/xhci_ctl.c` (their callers), `tests/host/test_xhci_adapt.c` and `xadapt_life.c`; rdc-usb-windows `wt/w3` at `f5dc8649`: `src/wdm/rdcu_hcd_ctl.c` (`hcdIsrDpc`, `HcdCtlMsg4Barred`, `HcdCtlMsg4Lost`) and `src/wdm/rdcu_hcd_power.c` (whole), and the same file's `hcdIsrDpc` before step W3 (`a073f54f`).

## 1. The change (question 1418)

- `xhciAdaptCtlDeferred` asks the drain to re-arm the interrupter only when the delivery is not polled and the host's `HcdCtlMsg4Barred` answers 0.
- `xhciAdaptPowerResume` gives `XhciTolTerminalEx` the host's `HcdCtlMsg4Lost` as mode 4's loss, in place of 0.

Both names are already the host's, declared in `src/xhci/xhci_ctl.h` and called by the core's pre-pass (`xhci_ctl.c`); the off unit (`xhci_adapt_off.c`) answers 0 to both, so a host that links it is unchanged. Context: the bar is read in deferred context with no lock, as that driver's DPC read its own word; the loss in work context inside the resume.

The alternatives: (b) a start capability or a host service of the contract's own for the bar, at a new minor; (c) the host withholding deferred runs while barred, which would withhold the completions and the logical timers the deferred entry serves after its drain.

## 2. What stays

The adapter's suspend, shutdown and hand-back; every other host's behaviour (the off unit's answers); the contract's declarations.

## 3. Tests

`tests/host/test_xhci_adapt.c` takes the off unit's `HcdCtlMsg4Barred` under another name and answers the bar from the suite (record 0068's case in `testLife`): under a line, a deferred run barred re-arms nothing and one after the bar is lifted re-arms again. Two altered copies of `xhci_adapt.c`, each caught: the bar not read, the bar read inverted. Host-only (rdc-usb-windows's step W3 carries the guest reading of its cutover).

## 4. Questions

- **1418. Mode 4's bar and loss on the contract** (section 1): (a) the adapter reads the host's existing `HcdCtlMsg4Barred` in its deferred entry and `HcdCtlMsg4Lost` in its resume's terminal, no declaration changed, no contract minor (recommended: the smallest change, parity with the bus driver's drain and resume, every other host unchanged); (b) a start capability or a host service at a new minor; (c) the host withholding deferred runs while barred. Decided as (a).
