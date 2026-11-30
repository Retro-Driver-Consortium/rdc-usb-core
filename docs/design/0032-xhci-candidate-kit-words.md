# 0032: the xHCI candidate's kit-named words: what goes now, what stays and why

Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). The blanket agreement for existing records applies (roadmap, "Decided"). Written before its code. No question: every change here keeps behaviour, and what is left is left for a step that already has its place.

## 1. Why

Record 0031 left `xhci_compat.h` holding the words the candidate takes from the kit's vocabulary (question 59 (a): "until their uses go"). Counted in the candidate's code after record 0031 (comments left out): `KIRQL` 63 and `PKIRQL` 4, `KSPIN_LOCK` 6 and `PKSPIN_LOCK` 2, `NTAPI` 60, `IN` 43 and `OUT` 18, `UNREFERENCED_PARAMETER` 21; and the NT type names `ULONG_PTR` 39, `WCHAR` 12, `PUSHORT` 5, `PCHAR` 3, `PWSTR` and `PCWSTR` 1 each.

## 2. What goes now

1. **The staging lock's `KIRQL`.** Staging's moved code (`xhci_staging.c`, 13 functions) takes the host's staging lock through the interim seam `HcdStageLock(host, &oldIrql)` and `HcdStageUnlock(host, oldIrql)`, a `KIRQL` local each. Every caller is the core's, so the lock goes straight to the contract's form, `RdcuSvcStageLock` and `RdcuSvcStageUnlock` (`rdcuhost.h`), whose token each caller keeps in an `RDCU_TOKEN` local in place of its `KIRQL`: no placeholder is needed, as it was for the controller lock (record 0030, section 8), whose callers include the host's. In the two functions where one local served the controller lock and then the staging lock, the staging lock takes a local of its own (`stageToken`). The seam's two declarations leave `xhci_staging.h`. The Windows host gives the two services on the same spin lock its own staging code takes (`HCD_CONTROLLER.StageLock`), the acquire's IRQL as the token, in place of `HcdStageLock` and `HcdStageUnlock`; so each release returns to the IRQL its acquire found, as before. The edits are the map's (`hcd-ranges.json`): the 37 lock lines, already edits, change their text; each declaration is a new edit.
2. **`KSPIN_LOCK`.** Its one use is the declaration of `HcdSvcControllerLock` in `hcd_svc.h`, which nothing calls since record 0030's section 8 (the controller lock is the contract's). The declaration goes (an adaptation of `hcd_svc.h`), and with it `KSPIN_LOCK` and `PKSPIN_LOCK` from `xhci_compat.h`. The Windows host's definition of the function is left as it is, unused, with its file.

## 3. What stays, and why

- **The controller lock's `KIRQL` placeholder** (about 50 locals in the candidate and the parameter of `XhciControllerLockAcquire` and `XhciControllerLockRelease`). The functions' signature is shared by 296 call sites of the Windows host's `src/wdm`; their `RDCU_TOKEN` form (record 0030, question 57 (b), the end form) is a step of the host's, taken with the host's own move of those files (the executor note's step 5), and not while other work is open in `src/wdm`.
- **`NTAPI`.** 58 of the 60 are the usbport ABI's function-pointer types in `xhci_usbport.h`, which the miniport's registration packet still describes and whose layout assertions the suites check; the other two are the command watchdog's callback, armed through the host's timer service (`HcdSvcArmTimer`), which record 0006's choice 5 replaces (task 4.6, the next record). They go with those.
- **`IN`, `OUT`, `UNREFERENCED_PARAMETER`** and the NT type names: annotations and names, not the kit's mechanisms; question 17 keeps the NT names ("Keep NT names (Recommended)"), and `xhci_compat.h` gives them where no kit has.

## 4. How it is tested

`strip_compare.py`, `ranges.py check`, `find_citations.py`: 0; every `xhci_*.c` compiled alone with no kit header at `/W3 /WX` (host unit and the qemu flavour's defines); the candidate's host suites; `scripts/build.ps1`. rdc-usb-windows: arrival 0 differences, the four images built with their imports, the host suites; the staging lock is on the transfer path, but no IRQL, order or bound changes and staging is off by default (`RdcUsbDmaStaging`, default 0), so this step has no guest reading of its own: the next step that changes behaviour reads Windows 98 SE.
