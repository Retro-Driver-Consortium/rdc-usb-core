# 0106 - Intel EHCI-to-xHCI port switchover helper

## 1. Scope and hardware

Add a source-level helper in `src/common/rdcupsw.c` and `rdcupsw.h`.
Policy, ownership and PCI access come from the caller. The private Windows
switchover path continues as before. `RdcuCtlStart`, the `RDCU_START`
layout and the `RDCU_SET_*` values stay as they are.
[Record 0107](0107-public-port-switch-binding.md) exposes the opt-in
callback through the xHCI part and advances the contract minor to 39.

Use the PCI configuration offsets recorded in `src/xhci/xhci_psw.h`.
USB3PRM (DCh) masks USB3_PSSEN (D8h), which enables SuperSpeed
terminations. XUSB2PRM (D4h) masks XUSB2PR (D0h), which routes USB 2.0
pairs. Program D8h before D0h so SuperSpeed termination is available
before moving the USB 2.0 pairs. Restore in the same order. For the
7-, 8- and 9-series PCH and C610/X99 register references, datasheet section
unverified. Use the local definitions and the strict list from
`src/xhci/xhci_psw.c`: Intel 8086h devices 1E31h, 8C31h, 9C31h, 8CB1h,
9CB1h and 8D31h, with subsystem 104Dh:90A8h refused (vendor in the low
word, device in the high word, DWORD 90A8104Dh). Confirm the live
xHCI class against `RDCU_PCI_CLASS_XHCI`.

## 2. Calls and restoration

`RdcuPswEligible` is a pure predicate callable in any context.
`RdcuPswApply`, `RdcuPswReapply` and `RdcuPswRestore` take an
`RDCU_PSW_IO` with a context and DWORD PCI read and write callbacks,
a caller-owned `RDCU_PSW_STATE` and an optional diagnostic reason output.
Call the three operations in serialized work context without a contract
lock across PCI callbacks. Bind the callbacks and zero-initialized state
to one owned PCI function instance. The caller enforces that boundary
across retries, including against an identical replacement at the same BDF.
Only that function is accessed. Switching a connector can disconnect a
device from another owner's EHCI even though no EHCI register is accessed.

Apply is the caller's opt-in after admission, port-map preflight, verified
firmware takeover (or no legacy capability) and halt. Read vendor/device
at 00h, class at 08h shifted right by eight, and subsystem at 2Ch.
Preflight both masks and both route DWORDs before writing. A failed,
short or all-ones preflight read skips with OK and a reason unless it
proves loss, which returns GONE even before dispatch. Snapshot the masks and
original route values per instance and run. For each nonzero mask, set its
bits with a live OR and skip a matching value. Before dispatching a write,
reconfirm identity and mark its register pending. Check identity between
registers and again after the fresh route read immediately before each
rollback or restore write. A write requires OK with four bytes or
RDCU_E_PCI_UNCOUNTED with zero, and a full, exact readback. Read back
even after a failed or short dispatch unless loss is already proven.
An exact route readback may be all ones. A failed write status or
count still fails verification. Any dispatched write can have modified
the register.

On a mutation failure Apply tries immediate restoration under its
existing halt proof. It returns IO if rollback verifies, FAILED if
restoration remains pending, or GONE on proven loss. Fresh Apply refuses
an active baseline or pending restoration with FAILED. Invalid
arguments return PARAM. Explicit GONE or a successful four-byte
all-ones read at 00h proves loss. A failed route read or a failed or
all-ones subsystem read leaves identity uncertain until confirmed.
A different identity also prevents writes and retains pending state.
The caller can retire the state once it proves the bound instance gone.

For external Restore, the caller sets `RDCU_PSW_IO.HaltedOrFenced` to
assert a currently proven halt or safe fence while still owning the
instance. Restore with pending work refuses with FAILED without that
assertion. Read fresh route values and merge
`(live & ~mask) | (saved & mask)`. A matching full read discharges the
obligation without writing. Otherwise verify as on Apply. Attempt D0h
after a D8h failure if the function is still confirmed. An unverified
restore returns IO and leaves that register pending. Proven loss clears
obligations and terminates PCI access. A complete Restore ends the
baseline and is safe to repeat.

Reapply runs before resume admits work. It checks live identity and both
masks, refuses changed masks, and reads fresh route values using the
original snapshot for any later Restore. An inactive state with no
pending work is a no-op. A resume failure leaves the controller unresumed.
The caller uses the existing LOST/FAILED distinction for proved or
unproved stop and uses Restore for teardown, even if the old masks have
become unwritable. DOS stop and fresh start use a new baseline.

## 3. Private xHCI lifecycle

An optional host-supplied lifecycle callback and its context live
in the private `XHCI_CORE` in `src/xhci/xhci_core.h`. Its start phase
runs in `XhciInitController` on the admitted start after firmware
takeover and halt and before HCRST, port power, Run/Stop and enumeration.
`XhciCtlStart` propagates the exact status returned by a failing callback.
The binding answers APPLY with RDCU_OK, RDCU_E_IO, RDCU_E_FAILED or
RDCU_E_GONE; RDCU_E_PARAM stays RdcuCtlStart's own refusal.
Install the callback through `RdcuXhciPswBind` before an attempted
start (record 0107). The adapter keeps the private hook and context
stable through release and any BIOS hand-back retry.
The hook and its per-instance helper state live for that interval.
The binding owns all routing for the run, including skips. An unconfirmed legacy semaphore
skips Apply while preserving the ordinary firmware handoff policy.
Recovery resets do not begin a fresh routing run.

The hook receives APPLY, REAPPLY, RESTORE or GONE in serialized work
context without a contract lock. RESTORE asserts that the caller has
proved a halt or safe fence, and GONE retires caller state without
accessing PCI configuration. A hook that returns GONE has already
retired its state. RESTORE ends the baseline on OK or GONE. Proven loss
also refuses further starts and hand-back on that binding. A mapped
instance still reports BUSY on start until the host releases its mapping. Log phase
results and leave detailed helper reason logging to the binding.

Call its cleanup phase on failed start, stop and failed-resume teardown
after halt or a safe fence, before release, power-down or BIOS hand-back.
If cleanup verifies, preserve a later start failure's original status.
With unresolved restoration, retain the instance for safe retry and
refuse hand-back. Preserve halt-only behavior and the existing DMA safety
rules. On the helper-owned shutdown path restore once with the same proof,
and suppress the separate quirk's route zeroing even on skipped runs.
Keep the independent shutdown reset policy. The later Windows migration
must select a single owner and retain private mode 2 and Setup policy.
The adapter verifies HCHalted on the powered controller before Reapply.
It calls Reapply before controller resume, and a helper-owned resume
failure takes the existing stop path. A proved stop answers
LOST and an unproved stop answers FAILED. A resume retry after an
unproved stop retries teardown without reapplying or running the
controller. A repeated stop can retry pending restoration. Only the
first stop hands connectors back through the host step. A shortcut
that skips quiesce needs live halt or fence proof before restoration.
If checking a fence, confirm Bus Master Enable is still clear.
Shutdown is terminal for that routing run. Report an attempted routing
cleanup even when it must defer a restore or retire a gone binding. Release retries using the stop or failed-start
proof while PCI ownership is still held. Resetting start values preserves
that proof and the private binding while restoration is owed. BIOS return
checks unresolved restoration before handling the semaphore or the
no-capability outcome. While restoration stays owed it answers RDCU_E_FAILED
with REFUSED, nothing written, and a later call retries; a gone binding
answers RDCU_E_REFUSED. The start log identifies an Apply refusal as
a routing step.

## 4. Decisions

The recommended option (a) is selected for every question 1670-1679 in
the [roadmap](../roadmap.md#open-questions): private opt-in seam, caller
instance and stop proof, explicit disappearance criteria, refusal on
changed masks, private Windows policy, one shutdown routing owner,
counted or verified uncounted transfers, verified references only,
host admission for shared ports, and fake-PCI and regression evidence.

## 5. Verification

Run the registered host suite with a per-function fake PCI configuration
and access trace. Cover eligibility, read and write status/count handling,
register order, no-op cases, rollback and retry, identity and loss,
fresh masked restore, independent baselines and resume with changed masks.
On altered copies, remove the device or subsystem gate, restore zero,
discard unrelated bits, reverse route order, accept short or unverified
writes, omit rollback, or share a baseline. Record the assertion rejecting
each alteration. Check source boundaries, test registration and text.
Run the existing private switchover and shared-controller host tests.
The lifecycle tests also reject removal of the start hook, routing after
Run, unconditional shutdown route zeroing, discarded rollback or saved
bits, and shared baselines across controllers. See the
[host test record](../testing/0106-intel-port-switchover-helper.md).
