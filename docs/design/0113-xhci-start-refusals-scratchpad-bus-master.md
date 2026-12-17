# 0113 - xHCI start refusals: scratchpad count above 64, Bus Master Enable clear at start

## 1. Problem

A read-only audit of every place the host controller drivers refuse a
start, against what Linux, Windows and USBWIN 1.3 start, found two xHCI
refusals in this core that decline controllers the others run. The
maintainers chose to tolerate both. USBWIN is read in its 1.3 snapshot:
the scratchpads in `src/nt/src/hcxhci.c`, lines 707 to 729 (its hashes
are in record 0111), and the Command write in `src/nt/src/usbcore.c`,
line 2002 (SHA-256
571ef0f37b26f127f5012e3e5508b453f446f84755cdcb598fadb1ce180097f8, Git
blob 5b1b45c83c16d8b0342fa82cf1ed6eb4af668782).

- **A scratchpad count above 64.** HCSPARAMS2 Max Scratchpad Buffers is
  a 10-bit field (Hi:Lo, xHCI 1.2, section 5.3.4), so a controller may
  ask for up to 1023 buffers. The adapter refused any count above 64
  before allocating (`xhciAdaptCtlStart`), and the layout refused it
  again (`XhciComputeLayout`, `XHCI_LAYOUT_TOO_MANY_SCRATCHPAD`, step
  13). Linux `scratchpad_alloc` and USBWIN allocate whatever the field
  asks. The controller dictates the count, so a refusal here declines
  hardware for no reason the driver can repair.
- **Bus Master Enable clear at start.** The step-3 gate
  (`xhciCheckBusMaster`) refuses a clear bit unless this driver cleared
  it or the host granted the set (`RDCU_CAP_XHCI_RESTORE_BME`, record
  0108). Firmware with legacy USB support off may never set the bit. On
  hosts where nothing else owns the PCI Command register (Windows 95,
  98 SE and ME, NT 3.1 to 4.0 under rdc-winwdm, DOS) nobody sets it
  before the driver starts. Linux calls `pci_set_master()`; USBWIN sets
  the bit; this core's EHCI, OHCI and UHCI cores set it themselves.

## 2. Scratchpad buffers sized from the count

The controller block is sized from the count the adapter pre-reads,
up to 1023.

- Counts 0 to 64 keep the block's layout byte for byte: the same
  offsets and the same total as before, so a host sees no change for
  the controllers it already starts.
- Counts up to 256 keep the Scratchpad Buffer Array in its reservation
  in the first page (`XHCI_SPA_RESERVED`, 2048 bytes).
- Above 256 the array takes its own whole pages, after the pool rings
  and before the scratchpad pages, which move up by that many pages.
  xHCI 1.2 Table 6-1 gives the array 64-byte alignment and a PAGESIZE
  boundary; section 6.6 sizes the array from HCSPARAMS2, so an array of
  more than 512 entries on 4 KiB pages takes two contiguous pages, as
  Linux's single coherent allocation does. For a two-page array the
  adapter asks the host for an 8 KiB aligned block; the array's offset
  in the block is a multiple of 8 KiB, so the array stays within one
  64 KiB line. The adapter checks the granted device address against
  the requested alignment before passing the block to the core. It
  logs and frees a misaligned grant and returns `RDCU_E_NOMEM`, the
  same resource refusal as when the host supplies no usable block.
- The scratchpad pages stay the last region of the block, after the
  array's own pages, so record 0112's layout evidence
  (`xhciInitDmaEvidence`, `XHCI_INIT_DMA_SCRATCH_HIGH`, which tests the
  block's end) still describes the scratchpad range; the host test
  models 1023 scratchpads in a grant that crosses 4 GB.
- The largest block is 1061 pages (4,345,856 bytes, 425000h): 36 fixed
  pages, two array pages and 1023 scratchpad pages.
  `XHCI_HC_RESOURCES_SIZE` is now that maximum.
  `XHCI_LAYOUT_TOO_MANY_SCRATCHPAD` stays as a guard for a count above
  1023, which the field cannot give.
- Placement uses one block from `RdcuSvcDmaAlloc`, page aligned;
  8 KiB aligned above 512 entries. The block sits wholly below 4 GB
  (`XhciCheckResourceRange`), with no upper half programmed.
- The adapter logs the count when it is above 64
  (`xhci: scratchpad buffers 0x...`), so a field log shows the demand.

### 2.1 Host budgets

The block is one contiguous request, so a large count costs each host:

- **Windows (`rdcuxhci.sys`).** A common buffer of the adapter, charged
  to the boot ledger (64 MiB cap). An 8 KiB aligned request that a
  page-aligned common buffer does not meet is retried at twice the size
  (`RdcuSvcDmaAlloc` in `rdcu_hcd_csvc.c`), so a count above 512 may
  take up to about 8.5 MB of contiguous memory. A refusal is
  `RDCU_E_NOMEM`, a start refused for resources (Code 12), not a wrong
  start. Counts up to 64 cost what they did.
- **The 9x mass-storage boot host (RDCUMSBV).** `_PageAllocate` of
  contiguous pages below the 2 GB boundary the adapter states
  (`RdcuMsBqDmaPlan`); the same arithmetic.
- **DOS (rdc-usb-dos).** The block comes from the driver's pool, 3,840 KB
  by default and at most 7,104 KB (`/POOL:n`). Its documents count 100
  pages for each xHCI controller, which holds for counts up to 64. When
  rdc-usb-dos takes a core with this record, a controller with more
  than 64 scratchpads takes `count + 36` pages up to 256, `count + 37`
  from 257 to 512 and `count + 38` above 512, the extra pages being the
  Scratchpad Buffer Array's own: 128 takes 164 pages, 257 takes 294,
  512 takes 549 and 1023 takes 1061 pages, more than the default
  pool. Such a start is refused for memory where the pool is short,
  where it was refused at the scratchpad check before. rdc-usb-dos's
  pool notes (`dos-driver-limits.md`) need that sentence when it re-pins.

## 3. Bus Master Enable clear at start

Record 0108's grant already lets a host start the core with the bit
clear. The adapter marks `BusMasterCleared`; the step-3 gate passes the
clear bit; the restore step (`XHCI_INIT_STEP_BUS_MASTER_RESTORE`, 17)
sets it and reads it back. This record adds the rules the maintainers
set for using it and the adapter's two additions.

### 3.1 Rules

1. **Never set the bit while the controller may master with stale
   state.** The set happens only at the restore step, after the
   firmware handoff, the halt and HCRST with CNR clear, with the
   controller halted. Step 3 does not set it: with the grant it records
   that the bit was clear and will be set at step 17. The halt and the
   reset need no bus mastering.
2. **Where in the sequence.** The restore step runs after the reset and
   the DCBAA and command ring programming, and before the event ring's
   ERSTBA write and Run/Stop. It cannot move after the event ring:
   writing ERSTBA starts the Event Ring State Machine, which fetches the
   segment table at once (xHCI 1.2, 4.9.4 and 5.5.2.3.2), and a fetch
   with the bit clear is a Host Controller Error (record 0108, section
   3, read on QEMU's xHCI). DCBAAP and CRCR are only followed once the
   controller runs. The core does not set the bit before HCRST
   completes. Where the bit is already set and stale high halves must
   be zeroed, the core clears it before HCRST as a fence and puts it
   back at the restore step. A resume that restores saved state makes
   no reset. It sets the bit only once one USBSTS read shows the
   controller halted with CNR clear, HCRST reads clear and it decodes as
   the controller that was saved, and before ERSTBA. A restore refused earlier leaves the register alone. The
   reinitialisation that follows halts and resets the controller itself,
   and sets the bit only if it gets to the restore step.
3. **Upstream bridges.** A bridge between the controller and the root
   bus with Bus Master Enable or Memory Space clear cannot pass the
   controller's DMA or register cycles. The host checks them before it
   grants and refuses the start with a start-failure record of its own
   (rdc-usb-windows record 0271). Nothing writes a bridge's Command
   register.
4. **Which hosts grant.** Only hosts where nothing else owns the
   Command register: Windows 95, 98 SE and ME, NT 3.1 to 4.0 under
   rdc-winwdm, and DOS (already, record 0108). On Windows 2000 and
   later the PCI bus driver sets the bit at start; there the host does
   not grant, the gate refuses a clear bit as before, and the host
   records what it found.
5. **Resume.** A D3hot to D0 transition may reset the Command register.
   Where the start carried the grant, the adapter carries it into
   `RdcuCtlResume` (below), and both resume paths set the bit again
   after proving the controller halted.
6. **Message-signalled interrupts.** A message is a memory write by the
   controller, so it needs the bit. Windows 95, 98 SE and ME have no
   message delivery. On NT 3.1 to 4.0 the Windows host's unsupported
   test mode 4 is one, and the host does not grant with a message
   delivery, so a clear bit there still refuses at step 3. The
   controller raises no interrupt before Run/Stop and INTE, which follow
   the restore step.

### 3.2 The adapter

- **Step-3 evidence.** With the grant the adapter reads the Command
  register once (a read) and logs `bme.clear.granted` or
  `bme.set.granted` with its value. An unreadable or all-ones read logs
  nothing here; the gate refuses it as before.
- **Resume.** `xhciAdaptPowerResume` sets `BusMasterCleared` before
  `XhciResumeController` when the start's capabilities carried the
  grant, and logs `bme.resume.granted`. The Restore State path
  (`xhciRestoreBusMaster` after its halt proof) and a reinitialisation
  (the restore step) then set and read back the bit. Without the grant
  the resume sets the bit only where the core itself cleared it, as the
  suspend's quiesce does when the controller will not halt.

This change needs no host contract minor-version bump. A granting host's
behaviour is a superset stated in `rdcuhost.h` and `src/include/README.md`.

## 4. What stays

- HCSPARAMS2 reading all ones, a short capability window: refused before
  allocating, as before.
- The gate still reads the Command register on every start and refuses
  an unreadable or all-ones register; the restore step still refuses a
  failed write or a bit that does not read back set.
- The init evidence from record 0112 keeps its existing format and its
  scope: it describes a refusal by the engine's initialization. The
  adapter refuses some starts before that begins, and such a start
  leaves the evidence empty, with no step and no valid word. These are a
  register window too short for the capability registers, HCSPARAMS2
  reading all ones, staging or DMA memory that the host does not supply
  or supplies misaligned, and a host that refuses the step before the
  reset. The short window, the unreadable HCSPARAMS2 and the misaligned
  block each put a line in the log, without a register value. The
  others are told by the start's status. A start refused before the
  adapter resets the extension (a bad parameter, a controller already
  started, a private route still owed) leaves the previous start's
  record as it was.
  `XHCI_LAYOUT_TOO_MANY_SCRATCHPAD` remains a defensive layout guard.
  On restart the decoded count must still match the existing grant's
  layout size.

## 5. Tests

- `test_membuf`: every count 0 to 64 against the old geometry; hand
  computed layouts for 65, 256, 257, 512, 513 and 1023; 1024 refused.
- `test_xhci_adapt`: 200 and 513 scratchpads through `RdcuCtlStart`
  (the grant's size and the 8 KiB alignment). For 513 scratchpads, a
  fake allocator also returns a block aligned to 4 KiB only. The
  adapter must log the alignment refusal, free the grant and leave
  the core uninitialised. The step-3 assertions check the logged
  Command value. `testBmeResume` drives the fake `XhciResumeController` in
  `tests/host/xadapt_life.c`. The fake models the Command write and
  read-back when the adapter passes the grant; an ungranted resume
  writes nothing.
- `test_xhci_fwhalt`: the real initialisation fills DCBAA entry 0 and
  every array entry for 0, 64, 200, 513 and 1023 scratchpads.
- `test_xhci_zero64`: one sequence of PCI and register accesses shows
  HCRST and CNR read clear before the only Command write, and the bit
  read back before ERSTBA and Run/Stop. It also drives both paths of
  the real `XhciResumeController`, with the fixture setting
  `BusMasterCleared` itself. These checks characterise existing core
  behaviour and pass before and after the adapter change. Its refused
  restores (never ready, another controller, ready but running, still in a
  reset, running from the start) test the order rule 2 states and fail on
  the core before it. For the one running from the start, which was always
  refused, only the reported status is new. For the two that run the suite
  also checks that the reinitialisation clears Run/Stop before it sets
  HCRST.

The scratchpad regression checks and, for the BME adapter change,
`testBmeResume` and the step-3 note checks fail before their fixes and
pass after. See `docs/testing/xhci-scratchpad-layout.md` and
`docs/testing/xhci-bme-start-resume.md`. Guest readings are rdc-usb-windows
record 0271's.
