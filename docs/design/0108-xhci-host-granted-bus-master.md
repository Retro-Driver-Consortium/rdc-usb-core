# 0108 - xHCI Bus Master Enable granted by the host, set before the event ring

## 1. Problem

A host that owns its function's PCI configuration itself, the DOS host
among them, stops the xHCI core, hands the controller back and later
starts it again. Before the second start it restores the configuration
it saved, BARs first and the Command register last, with Bus Master
Enable (bit 2) clear: no DMA the old programming may still describe can
reach memory while the BARs change. The fresh start then refused the
controller at its bus-master gate (`XHCI_INIT_STEP_BUS_MASTER`, the
Command register as its status). The gate accepts a clear bit only when
`BusMasterCleared` says this driver cleared it itself, and the start's
reset of the extension (`XhciCtlStartReset`) has dropped that mark. The
start failed with `RDCU_E_FAILED` before the firmware takeover.

The host cannot set the bit itself before the start. That would let the
controller master the bus with the old programming still in its
registers, before the core's halt and reset.

## 2. Contract 0.40

`rdcuhost.h` adds a capability bit of `RDCU_START.Caps`:

```c
#define RDCU_CAP_XHCI_RESTORE_BME 0x00000010UL
```

A host states it when it owns the function's PCI configuration and
grants the core the set of Bus Master Enable for that start. The xHCI
adapter marks `BusMasterCleared` after the start's reset of the
extension, so the grant is the one start's: a later start without the
bit finds no mark. The gate then accepts a clear bit, and the restore
step (`XHCI_INIT_STEP_BUS_MASTER_RESTORE`) sets it and reads it back
set. A bit already set is not written. The other cores ignore the bit.

What the grant does not change: the gate still reads the Command
register on every start, and refuses one that cannot be read or that
answers all ones. The restore step refuses a write that fails, a
read-back that fails or answers all ones, and a bit that does not read
back set. Each refusal is before Run/Stop, with the mark left set.
Without the bit a clear Bus Master Enable refuses the start as before;
a Windows host, which does not state it, sees no change at the gate.

## 3. The restore step before the event ring

The restore step moves from after step 10 (the event ring) to between
step 9 (the command ring) and step 10, after the reset, with the
controller halted. Writing ERSTBA starts the Event Ring State Machine,
and the controller fetches the segment table at that write (xHCI 1.2,
4.9.4 and 5.5.2.3.2). A fetch made with Bus Master Enable clear fails.
On QEMU's xHCI the DOS host's first trial set the bit after the event
ring and the start ended at the run step with Host Controller Error
(USBSTS 1000h); with the step before the event ring the controller ran.
That is a single emulator reading. DCBAAP and CRCR, written before the
step, are only followed once the controller runs. The zeroing of record
0069 keeps its fence: it runs before the reset, and its high halves are
zero when the bit is set, so ERSTBA's low half is written beside a zero
high half, as on a controller that kept none.

The move applies to every path that reaches the step, the restore owed
after this driver's own quiesce and the zeroing's fence (record 0069)
included: those set the bit after the same ERSTBA write and had the
same exposure. The step's number (17) is kept, as logs read it; its
comment in `xhci.h` records that it now runs before step 10. A refusal
at the step during the in-place recovery now leaves the event ring
unprogrammed; the recovery's continuation sets the bit and runs the
whole sequence again, as before.

`XhciCtlPswSafe` reads a set mark with a Command register that answers
with the bit clear as the fence proof. After a granted start that
failed before the restore step, that is what the hardware shows: no
master can reach memory, so a routing restore may proceed.

## 4. The host's half

The DOS host states the bit on a fresh start of a stopped xHCI function
whose configuration it saved and restored; the cold first start does
not state it. Its model test checks that order. Its emulator readings
of the restart after the Windows broadcast, with and without its
routing option, are the DOS host's to record.

## 5. Verification

- `tests/compile/contract_host.c`: the minor 40 and the bit, apart from
  the four before it.
- `tests/host/test_xhci_zero64.c`, the whole start on its register
  model: granted and found clear, one Command write with the bit and
  Memory Space kept, after HCRST and before the first ERSTBA write after
  it, the run step reached, nothing owed after; granted and found set,
  no Command write; not granted and found clear, refused at the gate
  with the Command value and nothing written; granted with a Command
  register that answers all ones, refused at the gate with nothing
  written; granted with a write that does not take, refused at the
  restore step with the mark kept and no ERSTBA written after the
  reset. The model never shows HCHalted at the run step, so Run/Stop
  itself is not written there; the step reached is the evidence of
  order.
- `tests/host/test_xhci_adapt.c` with `xadapt_life.c`: the mark the
  controller's initialization finds, clear without the bit (a stale
  mark cleared), set with it, clear again on the next start without it.
- Altered copies of `xhci_init.c` and `xhci_adapt.c`, each failing its
  suite on both compilers: the step back after the event ring; the gate
  accepting a clear bit without a mark; the restore trusting its write;
  the adapter ignoring the bit, marking before the extension's reset,
  or marking whatever the bit. The
  [host test record](../testing/0108-xhci-host-granted-bus-master.md)
  names each copy and its failing assertion.
