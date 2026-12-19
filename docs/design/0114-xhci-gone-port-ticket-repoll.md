# 0114 - Re-poll xHCI Gone port withdrawal tickets
Agreed under the maintainers' standing decision after an independent design review, before its code was written. This record covers release 2 task 4.14. Related to [record 0075](0075-xhci-root-ports-at-start.md), which starts root-port enumeration for hosts of the contract alone.

## 1. Evidence and scope

The code below was read in the task 4.14 checkout from 0.2.0.0 (base
`f0a2fe43`). In `src/include/rdcuhost.h`, `RdcuSvcDevAbsent` may return a
nonzero ticket, valid until `RdcuSvcDevAbsentDone` answers true. In
`src/xhci/xhci_adapt.c`, `HcdDevicePdoGone` returns that ticket (or one saved
by an earlier absence), and `HcdDevicePdoExists` inverts the completion answer
for that ticket. Zero means there is nothing to wait for.

In `src/xhci/xhci_enumctl.c`, `hcdPortQuiet` checks the ticket during
teardown's immediate settlement. The later removal section of
`HcdEnumService` takes and clears `PortPdoRemoved`, calls `hcdSettleGone`
for marked Gone ports, and calls `hcdSettleWaiting` when any removal bit was
set. A search of this repository found reads and clears of
`PortPdoRemoved` and no setter. A host that supplies no removal indication
can therefore complete a ticket while the port stays Gone across subsequent
passes. The next connection can have its change acknowledged and still
receive no reset or enumeration. In `src/xhci/xhci_enum.c`, `XhciEnumStep`
takes Gone to Empty on `XHCI_ENUM_EV_PDO_REMOVED`.

According to the rdc-usb-dos issue draft, an emulator reading on
MS-DOS 6.22 and qemu-xhci showed successful teardown commands and a port
status change consumed after replug, with no subsequent reset or
enumeration. The draft identifies deferred class withdrawal in
`src/adapt/rdcuclch.c` (`RdcuClChAbsent`). The emulator reading was not
read here. In the rdc-usb-windows source read for this record,
`src/wdm/rdcu_hcd_pdo.c` (0.1.9.0, lines 3193 and 4044) passes
`PortPdoRemoved` to `hcdPortNotify`.

The standalone `RDCUMSBV.VXD` Own build in rdc-usb-windows
(`scripts/build-msbv-own.ps1`) also links `xhci_adapt_off.c`. Its polled
controller host (`src/vxd/msbv/rdcumsbo.c`) supplies no `PortPdoRemoved`
indication. Its class binding forwards withdrawal tickets through
`RdcuSvcDevAbsent` and answers their completion through
`RdcuSvcDevAbsentDone` (`src/vxd/msbv/rdcumsbh.c`). Keep `GoneTicketPoll`
enabled in this image so completed withdrawals can be settled on a work
pass. The adapter suite checks the off provider with the VxD's polled
start and zero capabilities.

The common-layer precedent is `src/common/rdcudev.c`, `UsbDlSlotFree`:
poll a nonzero ticket outside the lock, keep the slot unavailable while
pending, and clear the ticket when done. `DevAlloc` in
`src/common/usbenum.c` uses this during the UHCI, OHCI and EHCI slot sweep.
The xHCI equivalent applies to a port and runs on ordinary work passes,
including passes with no new device event.

## 2. What changes

Add the adapter-object flag `RemovalNotSignalled` beside `RootPortsAtStart`
in `src/xhci/xhci_adapt.h`. It means the host never sets `PortPdoRemoved`.
As with `RootPortsAtStart`, `xhciAdaptCtlStart` clears the new flag on
every start before calling `HcdCtlStartSettings`. In
`src/xhci/xhci_adapt_off.c`, `HcdCtlStartSettings` sets it beside
`RootPortsAtStart` (around line 343). The start copies
`RemovalNotSignalled` into the core's `GoneTicketPoll` field, which
`HcdEnumService` reads. `RootPortsAtStart` continues to control startup
enumeration. The host contract, its version, and the shared-layer
controllers stay as they are.

Add a separate `hcdPollGoneTickets` helper. Its scan is shaped like
`hcdSettleWaiting`: first the root ports, then the ports of live hubs.
On each running enumeration pass, `GoneTicketPoll` alone gates the scan.
Check the port's current state on every scan. For each Gone port with
`AwaitSerial != 0` or `AwaitHub != NULL`, use `hcdSettleGone` and call
`hcdMarkChanged` when the port leaves Gone. That sets a bit in
the pass's root `changed[]` or in the live hub's `Changed` word.
`hcdPortChanged` or `hcdHubService` and `hcdHubPortChanged` then read
current status. A device already present gets a fresh enumeration even
if its earlier change was acknowledged while the port was Gone. A later
connect follows ordinary change handling.

Call `hcdPollGoneTickets` in `HcdEnumService` after removal and cycle
handling and after the `RootHubStarted`, `ScratchVa` and `hcdHalted`
early return (around line 9086). `ControllerFailed` and other halted
passes leave the waits untouched by the sweep. The first running pass
after recovery sweeps before the invalidation-wide port inspection.
The WDM removal-bit snapshot and per-port processing stay as they are.
The `anyRemoved` call to `hcdSettleWaiting` keeps its existing predicate:
its root loop settles only ports with `AwaitHub` (lines 6184-6211).

| Port state or condition | Action | Result |
|---|---|---|
| Gone after removal | `Device != NULL` -> left to the drop/invalidation path. Otherwise follow the rows below. | A port holding a device record keeps its withdrawal state for that path. |
| Gone, ticket pending | Ask `HcdDevicePdoExists` for `AwaitSerial`. | Keep Gone with the same ticket. |
| Gone, ticket done | Clear `AwaitSerial`. | Settle `AwaitHub` if present. The completed ticket is retired even if descendants still wait. |
| Gone, `AwaitHub` present | Use `hcdHubQuiet` to settle the departed subtree. | Stay Gone until its ports have settled and hold no device records, then free the hub and clear `AwaitHub`. |
| Gone, quiet | `hcdSettleGone` feeds the existing removal event. | Leave Gone for Empty. |
| Left Gone on a root port or a port of a live hub | `hcdMarkChanged` re-marks the port in the normal inspection path. | Inspect current status and reset and enumerate a connected device as usual. |

### When the next pass runs

`RdcuCtlWork` in `src/common/rdcufront.c` dispatches to the core entry.
In `src/xhci/xhci_adapt.c`, `xhciAdaptCtlWork` runs `HcdEnumService`
on the normal started path and returns `RDCU_WORK_IDLE`.
`xhciAdaptCtlStart` publishes `RDCU_STARTED.WorkPeriodMs` as
`XHCI_ADAPT_WORK_MS`, 100 ms in `src/xhci/xhci_adapt.h`.
`RDCU_STARTED` and `RdcuCtlWork` in `src/include/rdcuhost.h` require
the host to call again by that period after IDLE. `RdcuSvcWakeWork` can
bring a call forward. The absence services specify no completion wake.

The DOS host relies on that 100 ms call after IDLE. In rdc-usb-dos,
`src/dos/rdcuhcc.c` lines 411-414, `due()` checks elapsed time against
`WorkPeriodMs`. The VxD executor for the 386 enhanced-mode host reads
the period in `src/vxd/rdcuvexe.c` line 89 and schedules its next call
after IDLE from that period (lines 249-253). The executor source was
read. An enhanced-mode xHCI runtime reading was not available here.

Keep the IDLE return and existing periodic work schedule. If a ticket
completes after its poll, the next eligible pass observes it even on a quiet
bus, with no completion wake, new timer or self-wake. The 100 ms is the
host's deadline to call again after IDLE, measured from the return. A pass
already in progress can take time to finish. Stop and cancellation end
normal service, and a wait preserved across a power transition is eligible
again when powered work resumes.

### Invariants and contexts

- An eligible sweep runs on the serialized, powered enumeration work path
  with a started root hub, scratch available and the controller running.
  Entry and helpers are in contract work context, with the host's power
  gate held in normal work and no contract lock held on entry to the sweep
  or across `RdcuSvcDevAbsentDone`. Preserve the controller lock around
  the existing snapshot and clear of host-produced words. Keep ticket
  state and hub traversal on the enumeration work sequence. The existing
  lifecycle callers of the settle helpers run in start or stop work context
  with the worker excluded. State these contexts on each added or changed
  function, including the sweep and marking helpers.
- Traverse root ports and live hub ports once per sweep. Reach draining
  hub ports only through the upstream `AwaitHub` links and `hcdHubQuiet`.
  Mark only the root port or live hub port when its own wait and its
  subtree are both quiet. The scan has a cost comparable to the existing
  `HCD_PORT_COUNT` loop in `HcdEnumService` (around line 9038).
  `HCD_PORT_COUNT` bounds port visits and `XHCI_TOPO_MAX_TIER` bounds
  recursion. Each waiting port gets at most one check from the added
  sweep per pass. Existing immediate teardown checks still apply.
- Preserve the teardown distinctions in `src/xhci/xhci_enumctl.c`.
  `HcdEnumDrop` calls `hcdDropAll` at stop, and can leave a port Gone.
  `HcdEnumInit` on start clears `AwaitSerial` and `AwaitHub` when it
  resets a port, but deliberately skips the reset of a still-unquiet Gone
  root port. Carry any such wait into the new work passes. Root-hub detach
  clears its waits through `hcdDetachPort` and `hcdPortGone`.
  `HcdHubFree` in `src/xhci/xhci_hubctl.c` clears both fields before
  reusing hub ports. Polling ends for cleared waits and never queries a
  retired ticket from the previous start.

## 3. Questions and options

**1683. How should a Gone port be made eligible for reuse when the host
supplies no removal indication?**

- **(a) Recommended:** Re-poll through the existing settle helpers and
  the contract's periodic work call, as in section 2. The scan is
  bounded and completion can wait until the next ordinary pass.
- **(b)** Ask `RdcuSvcWakeWork` while any ticket remains. This brings the
  next call forward and can keep the worker runnable indefinitely for
  a stuck ticket.
- **(c)** Add a host-to-core completion notification that also wakes work.
  This gives prompt completion and requires a contract change and a
  notification from every affected host.

**1684. How should the periodic path be checked?**

- **(a) Recommended:** Add the host cases below before the implementation.
- **(b)** Exercise replug in an emulator alone. This checks the whole
  path on one host, with less control of pass boundaries, lock state and
  the indefinite wait case.

**1685. What should gate the Gone-ticket sweep?**

- **(a) Recommended:** Add `RemovalNotSignalled` to express that the host
  never sets `PortPdoRemoved`.
- **(b)** Reuse `RootPortsAtStart`.
- **(c)** Run the sweep on all hosts with no gate.

## 4. How it will be tested

| Case | Host suite and expected observation |
|---|---|
| 1. Root port | `test_x98_enumport` uses the real `HcdEnumService` and scripted PORTSC. Withdraw a presented device, return pending on pass N and done on N+1 without removal bits or a completion wake. Script a new connect and verify reset and fresh presentation. Also connect while Gone and consume CSC before the done pass, then require the re-mark alone to lead to reset and presentation. Extend the existing link and presentation fakes beyond inspection for these cases. |
| 2. Hub port | `test_xhci_enumctl` extends its scripted withdrawal ticket and supplies hub status, reset and presentation fakes to drive the real hub enumeration orchestration. Check pending on N, done on N+1, then reset and fresh presentation on the same downstream port. Also connect while Gone and consume the hub-port connect change before the done pass, then require the re-mark alone to lead to reset and presentation. For both root and hub ports, make the ticket become done and deliver a new connect in the same pass. Verify that the sweep runs before inspection in that pass and the connect leads to reset and fresh presentation. Also withdraw a hub with a child still pending: the upstream ticket can finish first, the draining hub stays retained, and only the upstream port is re-marked when the last descendant settles. |
| 3. Ticket never done | `test_xhci_enumctl` checks Gone across repeated passes, one added query per eligible pass for the waiting port, and progress on another port. `test_xhci_adapt` checks through the public work entry that ordinary passes return IDLE without extra wake or timer requests. |
| 4. Stop, start and recover while waiting | `test_xhci_enumctl` drives real `HcdEnumDrop` and `HcdEnumInit`: a completed wait clears at start, while a pending Gone root wait survives and settles on later work. Check that detach and freed hub ports lose their waits. On a failed or halted pass, check that a retained wait is untouched and receives no sweep query. On the first running pass after recovery, check that the sweep settles the completed wait before the invalidation-wide inspection. `test_xhci_adapt` checks work admission and the same periodic schedule after restart, with no work polls during stop. |
| 5. WDM removal indication | `test_xhci_enumctl` models the host of the xHCI part with periodic polling disabled. Check that no new query is made on an unmarked pass and that the existing `PortPdoRemoved` service and hub settlement still run on a marked pass. On that pass, a root port waiting only on `AwaitSerial` with no removal bit of its own gets no new query. `test_xhci_adapt` checks that `RemovalNotSignalled` is clear for the WDM host of the xHCI part. |
| 6. No ticket | `test_xhci_adapt` checks zero from absence and no completion query for zero. `test_xhci_enumctl` checks that the scan adds no completion queries or change marks on idle passes without a Gone wait, including after the last wait settles. A subtree-only wait is still eligible for settlement. |

In `test_xhci_adapt`, use `xadapt_life.c`'s service stub and a fake host
clock to schedule the next public `RdcuCtlWork` call from IDLE and the
advertised work period alone. Assert that each eligible call reaches
enumeration, the period is 100 ms, and the core requires no wake to keep
servicing work. Keep the real port transitions and poll counts in the
enumeration suites. Check polling outside the contract locks.

Run these suites with the host run in `scripts/test-usb.ps1` using MSVC 6.0
and Open Watcom 2. In `docs/testing/`, record the suites, hosts, pass and
poll observations, and reset and presentation outcomes. The DOS replug
scenario in section 1 is the emulator reproduction to repeat with the new
core when its host moves the pin. Record any such reading and its count
separately.

The [host test record](../testing/xhci-gone-ticket-sweep.md) gives the results.
