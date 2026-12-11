# Record 0107 host tests - public xHCI port-switch binding

The initial Windows build-host run rebuilt `test_xhci_adapt` and `test_rdcupsw`
using `scripts/test-usb.ps1 -Suite test_xhci_adapt,test_rdcupsw -Rebuild`.
Both suites exited 0 on MSVC 6.0 and Open Watcom 2 with zero build
warnings. The adapter suite passed all 2215 assertions on each compiler.
The tests used a fake xHCI window and fake PCI configuration.

The adapter suite installs the callback on an opaque handle and checks
both null and EHCI handle refusals. The EHCI fixture zeroes the fake
controller head before assigning its core. A fresh xHCI adapter tests
one flag at a time for `Started`, `Mapped`, `CommonBufferPinned`,
`HaltKept`, `PswOwed`, `PswGone`, `Gone`, `BiosOwed` and `BiosGiven`.
The admitted short-window failure sets `StartUnreleased` with
`Started` and `Mapped` clear, and the binder returns `RDCU_E_BUSY`.

The lifecycle test runs Apply through the public binding. It exercises
release and BIOS hand-back with a routing restore still owed, checks
both rebind and unbind refusals, and checks that the original context
is called again. After routing is restored, it forces a firmware
refusal and verifies that a refused rebind preserves the stored hook
and context. It retries hand-back and verifies that the replacement
takes effect on the next start. The stop-only unbind refusal preserves
the replacement hook and context. After release, an unbind with a
null hook and a non-null context clears both stored values, and the
next start leaves the routing helper inactive.

The complete rebuild of the host suites passed 161 suites on each
compiler with zero build warnings. The contract compile-only checks
passed for MSVC 6.0, WDK 7.1, Open Watcom 2, NT 4.0 DDK and the
Windows 2000 DDK.

## Initial altered source copies

Each copy changes only `src/xhci/xhci_adapt.c` and rebuilds the same
adapter suite with `scripts/test-usb.ps1 -Suite test_xhci_adapt -Rebuild`.
Both compilers built each copy with zero warnings. The adapter test
program and the runner exited 1 for each alteration on both compilers.

| Altered copy | Change | Assertion that failed on both compilers |
|---|---|---|
| `ignore-running` | Omit `Started` from the binder. | `public binder refuses Started alone with BUSY` |
| `ignore-mapped` | Omit `Mapped` from the binder. | `public binder refuses Mapped alone with BUSY` |
| `ignore-unreleased` | Omit `StartUnreleased` from the binder. | `public binder refuses StartUnreleased alone with BUSY` |
| `ignore-pinned` | Omit `CommonBufferPinned` from the binder. | `public binder refuses CommonBufferPinned alone with FAILED` |
| `ignore-halt-kept` | Omit `HaltKept` from the binder. | `public binder refuses HaltKept alone with FAILED` |
| `ignore-psw-owed` | Omit `PswOwed` from the binder. | `public binder refuses PswOwed alone with FAILED` |
| `ignore-psw-gone` | Omit `PswGone` from the binder. | `public binder refuses PswGone alone with REFUSED` |
| `ignore-gone` | Omit `Gone` from the binder. | `public binder refuses Gone alone with REFUSED` |
| `ignore-bios-owed` | Omit `BiosOwed` from the binder. | `public binder refuses BiosOwed alone with REFUSED` |
| `ignore-bios-given` | Omit `BiosGiven` from the binder. | `public binder refuses BiosGiven alone with REFUSED` |
| `drop-unreleased-set` | Omit the assignment at start admission that sets `StartUnreleased`. | `short-window failure leaves only StartUnreleased among BUSY guards` and `public binder refuses StartUnreleased alone with BUSY` |
| `drop-context` | Store null instead of the supplied context. | `public binder delivers the callback context` |
| `keep-unbind-context` | Store the supplied context even when the hook is null. | `null-hook unbind clears the stored hook and context` |
| `allow-owed-rebind` | Permit a non-null replacement on a stopped, unmapped controller with restoration owed. | `public binder refuses rebind while restoration is owed` |

## Sentinel and failed-start hand-back follow-up

The adapter suite passed all 2230 assertions on MSVC 6.0 and Open
Watcom 2 with zero build warnings. Each of the ten isolated guards
received a non-null replacement and preserved both fields of the
sentinel binding. An admitted short-window start failed before mapping.
`RdcuCtlBiosReturn` returned `RDCU_E_BUSY` with `RDCU_BIOS_REFUSED`
before release, and `RDCU_OK` with `RDCU_BIOS_NOT_ACQUIRED` after
release.

Each new scratch copy changed only `src/xhci/xhci_adapt.c`. Both
compilers built each copy with zero warnings. Each adapter test program
and its runner exited 1. The table gives the first failed assertion
printed by both compilers for each copy.

| Altered copy | Change | First failing assertion on both compilers |
|---|---|---|
| `store-on-started-refusal` | Store both binding fields in the running-controller BUSY branch. | `public binder keeps the sentinel after Started` |
| `store-on-retained-refusal` | Store a non-null hook in the retained-state FAILED branch. | `public binder keeps the sentinel after CommonBufferPinned` |
| `store-on-unreleased-refusal` | Store both binding fields in the mapped or unreleased BUSY branch. | `public binder keeps the sentinel after Mapped` |
| `store-on-firmware-refusal` | Store both binding fields in the gone or firmware REFUSED branch. | `public binder keeps the sentinel after PswGone` |
| `ignore-bios-return-unreleased` | Omit `StartUnreleased` from the BIOS hand-back BUSY check. | `BIOS hand-back refuses an unreleased short-window start` |
