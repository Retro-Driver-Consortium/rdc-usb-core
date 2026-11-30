# Task 4.3: the xHCI core's direct calls and its types header, read where they stand

What was read to tick roadmap task 4.3 (question 830): the 17 direct calls of the operating system that record 0002, section 2.3 counts in `xhci_cmd.c`, `xhci_dbg.c`, `xhci_init.c` and `xhci_pci.c`, and the types header that replaced `xhci_compat.h` for the core's files, as they stand at this repository's commit `b68fec8`, on a branch made from it with no change of code. Read on the build host. No harness, no guest and no machine was read for this record; the emulator readings the task rests on are those of the steps that made the changes, named below.

## The calls

Each call as `src/xhci` holds it at `b68fec8`, line numbers of that commit; the rows of record 0048, section 2, read again.

| Calls | File and line | Now |
|---|---|---|
| 1, 2: the controller lock | `xhci_cmd.c` 136, 145 | `RdcuSvcCtlLock` and `RdcuSvcCtlUnlock` on the core's host handle, the token in `XHCI_CORE.CtlLockToken` (record 0030, section 8) |
| 3, 4: the start epoch | `xhci_cmd.c` 504, 508 | `RdcuSvcAtomicAdd(&xhciStartEpoch, 1)` |
| 5 to 10: the live channel's mask, flag, port write and debugger print | `xhci_dbg.c` 104 | `HcdDbgEmit(line, len)`, the host's (record 0030, section 8, question 58) |
| 11: the current IRQL | `xhci_dbg.c` 169 | `HcdDbgContext()`, the host's |
| 12, 13: the stalls after HCRST and of the AMD halt | `xhci_init.c` 1111, 3727 | `RdcuSvcStall` |
| 14, 15: the register accessors | `xhci_pci.c` 43, 49 | `RdcuSvcRegRead32`, `RdcuSvcRegWrite32` on the BAR's mapping |
| 16, 17: the 20 us steps | `xhci_pci.c` 334, 421 | `RdcuSvcStall(XHCI_STALL_STEP_US)` |
| (18): the ASMedia stall | `xhci_quirkctl.c` 178 | `RdcuSvcStall(HCD_QK_ASM_WAIT_US)` |

Ten of the seventeen call services of `src/include/rdcuhost.h`. The seven of the test build's live channel are two calls to the host declared in `xhci_dbg.h` (lines 127 and 128, under `XHCI_DBG_TRACE`), not in `src/include`; the contract has no context query (record 0006, G6). Question 830 takes that form as meeting the task.

## The reading

| What | Result |
|---|---|
| A search of `src/xhci` and `src/usb4` for the seventeen calls' names (`KeAcquireSpinLock`, `KeReleaseSpinLock`, `InterlockedIncrement`, `InterlockedExchange`, `KeRaiseIrql`, `KeLowerIrql`, `WRITE_PORT_UCHAR`, `DbgPrint`, `KeGetCurrentIrql`, `KeStallExecutionProcessor`, `READ_REGISTER_ULONG`, `WRITE_REGISTER_ULONG`) | none in code: the names are in comments, in the text of two `#error` lines of `xhci_dbg.c` (29, 82, `WRITE_PORT_UCHAR`), and in `UsbPortDbgPrint`, a member of a layout in `xhci_usbport.h` |
| A search of `src/xhci` for `#include <` and for `xhci_compat.h` | no `#include <`; `xhci_compat.h` named only in `xhci_types.h`'s comment that cites the source of its two macros |
| A search of `src/xhci` and `src/usb4` for `KIRQL`, `PKIRQL`, `KSPIN_LOCK`, `NTSTATUS`, `PDRIVER_OBJECT`, `PUNICODE_STRING`, `ExAllocatePool`, `ExFreePool` | in comments only |
| `src/xhci/xhci_types.h` read | includes `rdcutypes.h` alone; this repository's copyright line |
| `scripts/check-rules.py` | 161 files under `src/`, no operating-system header or name, no controller reaching into another; one pending exception, `<stdarg.h>` in `src/include/usbhsvc.h` (question 510) |
| `candidate/xhci98/test/run-host-tests.cmd`, MSVC 6.0 and WDK 7.1's amd64 compiler, `RDCU_HOST_AMD64_REQUIRED=1` | 55 suites, the two amd64 legs among them, 594,712 checks, 0 failures; `test_cmd` 1,143 checks, `test_dbg` 35,573; "Host tests PASSED." |
| `scripts/build.ps1` | see "The build" |

At `b68fec8`, `candidate/xhci98/xhci_compat.h` stayed, `IN` and `OUT` over `xhci_types.h` for rdc-usb-windows's files, and the candidate's suite `test_cmd.c` named it only in a comment; its `xhci.h` included `xhci_types.h`.

## Again after `8184ce3`

The branch then took in `8184ce3`, whose record 0051, step 5 (`6e960ad`) took `xhci_compat.h` out of this repository and emptied `candidate/xhci98`, the xHCI suites now in `tests/xhci98`. Read again on that merge (`d7ff2fc`): `xhci_cmd.c`, `xhci_dbg.c`, `xhci_dbg.h`, `xhci_init.c`, `xhci_pci.c`, `xhci_quirkctl.c` and `xhci_types.h` are the same as at `b68fec8` (`git diff --stat b68fec8 8184ce3` over them empty), so the table above and its lines stand; the three searches read as above; no tracked file includes `xhci_compat.h` (`tests/xhci98/test_cmd.c` names it in a comment); `scripts/check-rules.py` 161 files under `src/`, no fault; `tests/xhci98/run-host-tests.cmd`, MSVC 6.0 and WDK 7.1's amd64 compiler, `RDCU_HOST_AMD64_REQUIRED=1`: 55 suites, 594,712 checks, 0 failures, `test_cmd` 1,143, `test_dbg` 35,573, "Host tests PASSED." `scripts/build.ps1` was not run again on the merge.

## The build

`scripts/build.ps1` whole, over the tree of `b68fec8` with this record: BUILD PASSED. Among its lines: `tests/test-checks.ps1` 10 cases, 0 failed; the text check 604 files, ASCII with CRLF endings; the rule check as above; `scripts/test-usb.ps1`, 85 test programs with MSVC 6.0 and 85 with Open Watcom 2, every one exit 0; the link of `src/` 135 unresolved names on each of the four kits, 77 of them the xHCI core's host names, 0 outside the seam; the longest identifier under `src/` 45 characters; `strip_compare.py` over the candidate's plan (60 files, 0 differences) and over `src-xhci98.json` (104 files, 69 permitted regions, 62 of them adaptations, 0 differences); the range checks 0 failures.

## What the task rests on

| Part | Records | Kind |
|---|---|---|
| Eight of the seventeen calls and the ASMedia stall (record 0030, section 3) | rdc-usb-windows `docs/testing/executor-move-direct-calls.md` | host suites and checks; Windows 98 SE, an emulator reading, in QEMU, single |
| The controller lock, the live channel, `xhci_compat.h` without the kit (records 0030, section 8, and 0031) | rdc-usb-windows `docs/testing/executor-move-lock-and-types.md` | host suites and checks; Windows 98 SE, an emulator reading, in QEMU, single |
| The lock word and `src/xhci/xhci_types.h` (record 0048, steps 2 and 3) | `xhci-move-steps.md`, steps 2 and 3; rdc-usb-windows `docs/testing/xhci-move-staging.md`, "Steps 2 to 5" | host suites and checks; rdc-usb-windows's 22 images identical section by section to the build before, so no guest reading |
