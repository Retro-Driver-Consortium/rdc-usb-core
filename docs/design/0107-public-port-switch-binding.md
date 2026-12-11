# 0107 - Public xHCI port-switch binding

## 1. Decision and contract

The maintainer selected option (a), a public xHCI part entry. Add
`RdcuXhciPswBind` to `rdcuxhc.h` so an embedder with an opaque
`RDCU_CTL` can use the lifecycle in [record 0106](0106-intel-port-switchover-helper.md).
One function and four phase definitions suffice. The `RDCU_START` layout
and `RdcuCtlStart` signature stay as they are. The additive entry brings
the contract to 0.39. Embedders use the same minor when rebuilt.

```c
#define RDCU_XHCI_PSW_APPLY    0UL
#define RDCU_XHCI_PSW_REAPPLY  1UL
#define RDCU_XHCI_PSW_RESTORE  2UL
#define RDCU_XHCI_PSW_GONE     3UL

RDCU_STATUS RdcuXhciPswBind(RDCU_CTL *ctl,
                           RDCU_STATUS (*hook)(void *context, RDCU_U32 phase),
                           void *context);
```

The host calls in serialized work context with no contract lock held,
before an admitted start or after the ordinary stop and release sequence
with no remaining restoration or firmware hand-back obligation. A failed
admitted start must also be released. The binder neither calls the hook
nor accesses hardware. A null hook clears both stored values. A non-null
hook receives the supplied context unchanged, including a null context.

A null or non-xHCI controller returns `RDCU_E_PARAM`. The binder then
checks in this order: a running controller returns `RDCU_E_BUSY`; an
outstanding restore or retained stop/DMA state returns `RDCU_E_FAILED`;
a mapped controller or an attempt still awaiting release returns
`RDCU_E_BUSY`; a gone instance or outstanding firmware hand-back returns
`RDCU_E_REFUSED`.
A refusal preserves both values. The host keeps the hook and context valid
until a successful unbind or `RdcuCtlDestroy`, including through stop,
release and any hand-back retry. A subsequent start uses the same binding
unless the host has replaced or cleared it.

## 2. Using the routing helper

The host owns one PCI function instance and its zero-initialized helper
state. A hook using `src/common/rdcupsw.h` dispatches APPLY to
`RdcuPswApply`, REAPPLY to `RdcuPswReapply`, and RESTORE to
`RdcuPswRestore` with `HaltedOrFenced` true on the supplied halt or
fence proof. GONE retires that instance's helper state without PCI
access. A hook returning `RDCU_E_GONE` has already retired its state.
The callback context, timing, status handling and routing ownership
follow record 0106. The existing private Windows routing policy
continues for hosts that leave the callback unset.

## 3. Verification

Compile the public signature and phase values against the host contract.
Extend the xHCI adapter host suite to exercise Apply through the public
binder, handle validation, retained restoration and firmware hand-back,
replacement and unbind. Read the stored hook and context after refused
operations and after a successful unbind with a non-null context argument.

Check `Started`, `Mapped`, `CommonBufferPinned`, `HaltKept`, `PswOwed`,
`PswGone`, `Gone`, `BiosOwed`, `BiosGiven` and `StartUnreleased`
individually on a fresh adapter with only the flag under test set.
Attempt a non-null replacement and check that the sentinel hook and
context survive every refusal.

An admitted short-window start fails with `Started` and `Mapped` clear.
Until release, `StartUnreleased` makes both the binder and
`RdcuCtlBiosReturn` answer `RDCU_E_BUSY`. After release, firmware
hand-back proceeds and reports `RDCU_BIOS_NOT_ACQUIRED` when no ownership
was acquired. This enforces the existing release requirement in
`rdcuhost.h`.

In scratch copies, omit one binder guard at a time, omit the assignment
that sets `StartUnreleased` at start admission, discard the callback
context, retain the context on unbind, and allow a replacement while
restoration is owed. Also store a replacement in a refusing branch,
one branch per copy, and omit the BIOS hand-back check for
`StartUnreleased` in its own copy. Each copy must compile and fail its
corresponding assertion on both compilers. The
[host test record](../testing/0107-public-port-switch-binding.md) names
the copies and their rejecting assertions.
