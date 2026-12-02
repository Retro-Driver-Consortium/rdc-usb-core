# 0095. Return a failed xHCI abort to the caller

## Scope

A failed Stop Endpoint can leave marked transfers pending on a paused
pipe. The work-form cancel used by ABORT_PIPE waits for those transfers on
the same work sequence that must run the recovery drain. With no transfers
outstanding, it instead reports success for the failed abort.

xHCI98 handled this by completing ABORT_PIPE at once with hcdCfgAbort's
internal error (hcd_cfg.c 5186-5193, 7738-7758).

## Contract 0.38

The work form of RdcuXferCancel returns RDCU_E_IO when the hardware part
fails. This includes failure to stop or otherwise quiesce the endpoint
and a later Set TR Dequeue refusal. The core finishes the adapter's
completion pass and gate bookkeeping, then returns without waiting for
the marked transfers. The pipe stays paused. The cycle or controller
recovery the core requested can drain pending transfers from its own
work entry. If the device has already left, its departure owns teardown.
Stop and release can also drain them. The core keeps transfers when the
controller may still reach their memory.

RDCU_E_IO, like RDCU_E_CANCELLED, promises no drain. The caller must keep
everything a marked transfer touches until it has completed or been told
kept. Successful hardware aborts still take the work-form wait. Gate
refusal, pipe Users accounting and request-form cancellation retain their
existing behavior. The configuration queue reports RDCU_E_IO with exact
USBD status HCD_USBD_INTERNAL_HC_ERROR.

## Known limit: close and explicit cycle

The fix covers only the ABORT_PIPE work-form cancel (maintainers). Pipe
close and explicit cycle keep their existing waits as a known limit.

RdcuPipeClose calls XhciAdaptPipeDrain, and explicit RDCU_RESET_CYCLE
calls it for each open pipe (`src/xhci/xhci_adapt_dev.c:722` and
`src/xhci/xhci_adapt_dev.c:1238-1244`). After a failed hardware abort, the
drain still waits in 10 ms slices with no overall deadline. It can stall
if only recovery on the same work sequence can retire a marked transfer
(`src/xhci/xhci_adapt.c:929-985`, `src/xhci/xhci_adapt.c:1014-1018` and
`src/xhci/xhci_adapt.c:1050`). One trigger is Stop Endpoint returning
Context State Error while the endpoint is still Running, as seen on an
Intel 7 Series UAS endpoint (`src/xhci/xhci_cfgctl.c:3227-3234` and
xHCI98 issue 26, sections 1 and 3).

The direct class adapters can reach the wait through a class pipe close
or a live-device unbind with an outstanding transfer. This applies to
the DOS stack, including Windows running on it, and to the standalone
Windows 9x boot image RDCUMSBV.VXD Own body, which is outside normal
Windows packaging (rdc-usb-windows record 0085, section 3). Both copies
route close and unbind through AdClose and pass explicit RDCU_RESET_CYCLE
to RdcuDevReset (rdc-usb-dos `src/adapt/rdcuclad.c:1755-1770`,
`src/adapt/rdcuclad.c:1804`, `src/adapt/rdcuclad.c:2060-2085` and
`src/adapt/rdcuclad.c:2333-2340`,
and the same lines in rdc-usb-windows `src/vxd/msbv/adapt/rdcuclad.c`).
The DOS test calls that reset kind (`tests/dos-host/ctpipes.c:794-800`).
The shipping sources checked showed no caller requesting it in either
direct adapter.

Normal use of the Windows xHCI WDM driver bypasses these waits.
CYCLE_PORT and fault-driven device recovery queue enumeration teardown
directly (rdc-usb-windows `src/wdm/rdcu_hcd_urb.c:1585-1593` and core
`src/xhci/xhci_cfgctl.c:214-220` and `src/xhci/xhci_cfgctl.c:257-265`).
Its only route to RdcuPipeClose is select rollback, on handles opened
during the select and yet to be given to the client
(`src/xhci/xhci_cfgqueue.c:405-425`).

A bounded close or admitted cycle needs a distinct result that promises
no drain and lifetime rules for the handles and callbacks. Close needs
a teardown-only pipe reference and must defer stream close and
destruction. A cycle needs rules for when device and pipe handles become
invalid and when absence can be reported. Both need to retain storage
until the transfer completes or is reported kept, and every caller must
handle the result. A bare early return can free storage the controller
still owns, complete a request twice, or move the hang into unbind.

xHCI98 had the same gap. ABORT_PIPE, deconfigure, interface switch and
stream close returned on a failed Stop (xHCI98 `src/hcd_cfg.c:5186-5193`,
`src/hcd_cfg.c:5242-5250`, `src/hcd_cfg.c:7738-7758`,
`src/hcd_cfg.c:4996-5003`, `src/hcd_cfg.c:2574-2579` and
`src/hcd_cfg.c:6940-6951`). Ordinary pipe destruction drained and waited
after stop, disable or slot loss, with no general deadline (xHCI98
`src/hcd_cfg.c:1805-1807`, `src/hcd_cfg.c:1839-1840` and
`src/hcd_io.c:3257-3284`).

## Second cancel before recovery

A pause is counted. hcdCfgAbort takes another pause and attempts the
abort even when the endpoint is already paused. The host ABORT_PIPE latch
(HcdIoPipeLatch) marks requests ahead of dispatch without changing the
core's pause count. The second work-form cancel reports the new
attempt's result. A successful retry releases only its own pause.
If Stop still fails, the second call returns RDCU_E_IO with both pauses
held and no wait for the marked transfer. The fake models this path with the real pause and mark helpers
and an injected failure on both attempts. It supplies the recovery drain
explicitly and does not model the endpoint commands or host latch.

## Windows pairing

In rdc-usb-windows, the VxD class adapter's AdDrain in rdcuclad.c must
handle RDCU_E_IO like RDCU_E_CANCELLED. It must orphan the outstanding
work and retain its core-facing storage until the core settles it. The class
cancel and reset must receive failure. Its record 0060, line 254, must
also describe the ABORT_PIPE error and its no-drain result. This pairing
is owed before integration.

## Owed in rdc-usb-dos

The DOS copy of the class adapter needs the same RDCU_E_IO handling as
the Windows pairing. AdDrain must retain the core-facing storage and the
class pipe cancel and reset must propagate failure
(`src/adapt/rdcuclad.c:1810-1899`). That work belongs to rdc-usb-dos for
release 3 (maintainers) and is outside this change.

## Host tests

Exercise the real work-form entry through the front with a fake hardware
abort. Check the failed abort with an outstanding transfer and with an
empty set, submissions gated during the failure, and a second failure on
the still-paused pipe. Bound any unintended wait with the fake host's
cancel word. Require zero wait ticks and a single completion through the
modelled recovery drain in the outstanding-transfer regressions. In the
configuration queue rig, check both the exact error and the success
result. Run both Windows host compilers and the repository checks.

See the [build-host readings](../testing/xhci-abort-failed-stop.md).
