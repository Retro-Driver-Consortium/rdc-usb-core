# 0121 - xHCI: bulk and interrupt TDs end on a whole burst before a Link TRB, and the endpoint doorbell is read back
Proposed. Release 2 task 4.18; evidence in [issue 06](../issues/06-renesas-upd720201-wifi-and-uas.md); question 1705.

## 1. What changes

Two rules, each with its own setting. Each setting takes 0 (off), 1 (on for the
listed controllers only, the Renesas uPD720201 and uPD720202) or 2 (on for every
xHCI controller); the default is 1 (section 8; question 1707).

1. **Packet-boundary placement.** A bulk or interrupt TD that crosses a Link
   TRB puts a whole number of burst units before the Link TRB, where the unit
   is MBP = MaxPacketSize x (MaxBurstSize + 1) of the endpoint as programmed
   (xHCI section 4.11.7.1, Link TRB and TD fragments). For a High Speed bulk
   endpoint MBP is MaxPacketSize alone. Mult does not enter. The last data
   TRB of a TD, or a TD that does not cross, is not constrained.
2. **Doorbell read-back.** After each endpoint doorbell write (slot not 0),
   while the controller's latched rule is on (section 8), the
   same register is read once and the value discarded, so that the posted write
   has reached the controller before the lock is dropped (xHCI section 5.6:
   doorbell registers read as zero; the read is the flush).

What stays: the TD shape, residue arithmetic, short-IN termination,
control and isochronous transfers (isochronous keeps its own wrap padding,
`XhciRingEnqueueIsoGroup`), command and event rings.

A split TRB is two TRBs: the TD Size of each half is recomputed (in the packet
form and in the 0.96 KiB form), and the per-TRB lengths that the actual-length
and short-packet residue arithmetic sum follow the split, so the bytes of the
TD are unchanged.

MBP is taken from the endpoint context the core programmed, for every builder
of a Normal TD (the data paths of `xhci_xferio.c`, the staging and wide paths,
`xhci_botctl.c` and `xhci_hubctl.c`; control TDs are not Normal TDs and are
not touched), through one request field; `XHCI_NORMAL_REQUEST` carries
MaxPacketSize, MaxBurstSize and the PacketAlign setting. A SuperSpeed
bulk endpoint at MaxPacketSize 1024 and MaxBurst 15 has MBP 16384.

## 2. The decision taken (question 1705)

The task text said to shorten the last TRB, else bounce through a buffer of at
most one packet, as Linux does (`xhci_align_td`). The bounce copy needs a
mapping of the client's buffer. The core reaches client bytes only through
`RdcuSvcXbufMap`; rdc-usb-dos (`src/dos/rdcusvc.c`) and the usb-windows VxD
host (`rdcumsbh.c`) return `RDCU_E_NOT_SUPPLIED`, and the WDM host maps through
MDL windows that can fail, with `RdcUsbDmaStaging` 0 (the installed default)
pointing TRBs straight at client pages. So a bounce would need a mapping on
every transfer that crosses, on hosts that cannot give one.

Decided by the maintainers (the recommended option (a) of question 1705): no bounce copy. Place the TD
before publishing it, by splitting, then padding, then chunking (section 3).
Linux is the reference for behaviour only; the code is written here.

Decided with it (maintainers' answer on scope): the rules apply to every xHCI
controller, are on by default, and each has a setting that turns it off so that
a diagnosis can isolate it (section 8).

Revised by the maintainers (question 1707; maintainers: "0 for Off, 1 only for
upd, 2 everywhere"): each setting takes three values, as rdc-usb-windows's
`RdcUsbIntelPortSwitch` does: 0 off, 1 on for the listed controllers only, 2
on for every xHCI controller, at the user's own risk. The default is 1, as
installed and when the value is absent, so that a uPD720201 or uPD720202 has
both rules with no setting and every other controller keeps the behaviour it
had before this record.

## 3. Placement

Let d be the slots from Enqueue to the Link TRB (d >= 1, Enqueue never rests on
the Link). A TD of n data TRBs with cumulative byte prefixes P[0]=0,
P[1..n] is placed with p leading No-Op TRBs, 0 <= p <= d. The Link TRB then
follows data TRB k = d - p (when k < n). The crossing is allowed when
P[k] is a multiple of MBP. In order:

1. **No crossing** (n <= d): publish as today.
2. **Split.** With p = 0 the Link follows data TRB d: if the interval
   (P[d-1], P[d]] holds a positive multiple M of MBP, split TRB d at M: it
   becomes two TRBs, the first ending at M. No split is made when P[d] is
   already a multiple of MBP: the existing TRB boundary is used. The TD gains
   one TRB. Scratch capacity, the data cap and ring room are checked after the
   split; a split that would make N + 1 TRBs or overflow the scratch is not
   used, and the placement falls through to step 4.
3. **Pad to a split.** Otherwise choose the smallest p in 1..d-1 for which a
   split works (the Link then falls where one does).
4. **Pad past the Link.** Otherwise p = d: the TD starts after the wrap and
   contains no Link (this needs n <= usable capacity).

Pads are standalone Transfer No-Op TRBs, Chain, ISP and IOC clear, one TD each
(each is its own TD, so the Link TRB that follows a pad is not inside a TD).

### 3.1 The cap that keeps padding possible

The cap, the chunking it brings and the 511-TRB bound of the wide path apply
only while packet alignment is on for the controller (section 8). With it off,
as on a controller that is not listed at the default 1, the TD limits and the
513-TRB one-TD wide path stay as before this record.

Padding past the Link costs d pads, and d is below n and so at most N - 1. To guarantee that some placement
always exists, each TD holds at most N TRBs with 2N - 1 <= usable ring
capacity: 31 on the ordinary 64-TRB ring (capacity 62) and 511 on the
1024-TRB stream ring (capacity 1022). Padding alone can fail without the cap:
on the 64-TRB ring with d = 31, a TD of 32 TRBs, the first 31 of 16 bytes and
the last of 32, with MBP 512, has no crossing reachable by padding and padding
all the way round costs 31 + 32 = 63 slots, more than the 62 there are. That
list is synthetic: its first 496 bytes cannot make a first chunk of a whole
MBP within 31 TRBs, so the planner reports it impossible and fails the request
(a fixture holds this); a list of pages, which is what the hosts supply, always
chunks (a fixture holds that too).

The default data cap of 32 TRBs becomes 31 (the cap in `XHCI_NORMAL_REQUEST`
stays a request field). A request that needs more TRBs goes out as chunks through the existing planner
(`hcdPlanChunk`), which cuts a non-final chunk on a packet boundary, keeping
short-IN termination and the byte counts; the cap on a chunk's TRBs is the
planner's new bound. A chunk ends on a multiple of MaxPacketSize, as the
protocol asks of a non-final chunk, and not on MBP: a TD may end on any packet,
and the burst unit constrains only a TD that crosses a Link TRB, which only the
placement of section 3 decides. Cutting chunks at MBP would also starve the
per-stream page reserve of the UAS staging path at MaxBurst 4 and above.

The 513-TRB wide one-TD path (`hcdWideBigOne`, 2 MiB at any alignment) cannot
keep one TD on the 1024-TRB stream ring: 2 x 513 - 1 = 1025 is above the 1022
usable slots, and 2 x 511 - 1 = 1021 is not (512 gives 1023). Decided (question
1706): the cap is 511 and a URB that needs more is cut into packet-aligned (MaxPacketSize) TDs
by the existing planner; the stream rings stay at 1024 TRBs, so no pool of the
DOS or VxD hosts grows. With the setting off the 513-TRB TD stays as today.

### 3.2 Pressure and impossibility

A placement that does not fit the ring now is **temporary ring pressure**
(XHCI_XFER_BUSY, as today); one that cannot fit an empty ring is impossible
and fails the request, which the cap makes unreachable. A pad-only submission
has no completion and never wakes a waiter, so a placement is published whole
(pads and TD as one group, the first slot made valid last) or not at all; BUSY
leaves the queue and the ring unchanged.

## 4. Pads on the ring

* Separate pad metadata on the transfer (pad index and count). The Normal TD's
  `FirstIndex`, `TrbCount` and data range stay on the real TD, so `wholeTdIsData`
  and the short-completion path see only data. Isochronous already keeps
  `IsoPadIndex`/`IsoPadCount`; the bulk pads use their own fields.
* Retirement (`XhciRingRetireTd`) reclaims the pads ahead of the TD together
  with it. No transfer owns a pad.
* A Stopped event or saved dequeue on a pad is position evidence: the TD behind
  it has not started. It is never client bytes.
* Cancel and Set TR Dequeue place the dequeue at the surviving TD's head
  (past its pads, or at its first pad when the pads belong to a TD that
  survives) or at the enqueue point, with the right DCS and stream ID
  (`XhciXferStopPlace`, `XhciXferCancelPlace`, `hcdCfgCancelPipe`).
* When a cancelled TD becomes No-Ops, the Link TRB's Chain bit is checked: a
  Link TRB inside a cancelled TD carries Chain; a No-Op after it must not
  leave Chain set into a TD that is no longer there. The ring copies the
  Chain bit of the slot before the Link TRB onto it (`xhci_ring.c`), so a
  pad before the Link leaves it clear; a fixture holds a Link after a pad.
* Stale-tail tracking (`xhciXferForgetMidTdTails`) is invalidated over every
  overwritten slot, pads included.

A split promoted IN request on a 1024-TRB stream ring keeps one TD in
flight so a short packet cannot leave a later TD already running.
Other promoted requests, including an IN stream on the smaller fallback
ring, still pipeline two TDs. The wide pool reserves a shared SG slice
after its TRB scratch only when packet alignment is enabled. With alignment
off, the pool uses the legacy allocation size.
The adapter withdraws promotion at start with `XhciXferWideWithdraw` and
no host calls `XhciXferWideFinish`, so both fixes are dormant today, with
coverage from host fixtures only and no guest reading expected.

## 5. Doorbell read-back

`XhciWriteDoorbell` (`xhci_pci.c`) reads the same offset once right after an
endpoint doorbell write (slot != 0), inside the caller's lock and the existing
removal guards, before any poll promotion. The value is discarded; there is no
retry. Command doorbells (slot 0) are not read, nor any doorbell while the
controller's latched `DoorbellReadback` is off. The read goes through
`RdcuSvcRegRead32` on every host. The comment that argued against a read-back
("a read here would answer nothing") is rewritten: the read does not answer
anything, it flushes the posted write. The cost is one synchronous bus round
trip under the lock per endpoint doorbell.

## 6. What other stacks do

* Linux `xhci_align_td` (xhci-ring.c): shortens the last TRB before the Link
  TRB or bounces up to one MaxPacketSize; uses MaxPacketSize alone. It reads
  the doorbell back after writing it. Behaviour reference only.
* xHCI98 (read-only, `src/xhci_ring.c`, `src/xhci_xfer.c`, `src/xhci_pci.c`):
  has no packet-boundary rule at a Link TRB (a No-Op is placed only for a
  control TD that would start on the last slot, `src/xhci_xfer.c` near line
  1306), and its doorbell helper says it has no read side (`src/xhci_pci.c`
  near line 170). The core carried both.
* WINUSB 1.4: its cores are UHCI, OHCI and EHCI; the xHCI hits in the tree are
  USB client drivers, not a host controller. It has no rule to cite.

## 7. Tests

Host fixtures with altered copies (each copy must fail its fixture): mid-MBP
crossing allowed; pad miscounted; pad counted as bytes; cap off by one; a chunk
not ending on a MaxPacketSize multiple (chunks are MaxPacketSize chunks; the
burst unit MBP applies only at a Link crossing inside a TD); doorbell not read
back; cancel or dequeue on a pad wrong. Fixtures for the settings' values
(`test_xhci_adapt`, `test_ctlcommon`): 0 on a listed and an unlisted
controller, 1 on 1912:0014, 1912:0015 and an unlisted one (and on a listed
device of another vendor and a listed vendor's other device), 2 on an unlisted
one, absent on listed and unlisted, invalid, above 2, and the older tables, for
both settings and each apart from the other; the identity judged is the created
one. Fixtures for the setting: off gives today's layout and no read-back. The
placement planner is a pure function (d, n, prefix, MBP, free room) with a
table and an exhaustive sweep, plus ring fixtures for submit, retire, stop,
cancel, dequeue and a Link CH check, and the counterexample of section 3.1.
Images built: rdcuxhci.sys of rdc-usb-windows (all architectures) and RDCUDOS
of rdc-usb-dos against this core, then check-imports. A reading on a real
uPD720201 with the Wi-Fi adapter and the UAS stick, by the reporter, is owed
before the task closes (task 4.18-R).

## 8. Settings

The settings table of the host contract gets two entries, after
`RDCU_SET_ISO_QUEUE_MS` (table version and count raised as that one did):

| Setting | Meaning | Values | Default |
|---|---|---|---|
| `RdcUsbXhciPacketAlign` | the packet-boundary placement, TD cap and chunking | 0, 1, 2 | 1 |
| `RdcUsbXhciDoorbellReadback` | the endpoint doorbell read-back | 0, 1, 2 | 1 |

For each setting: 0 turns the rule off (the behaviour before this record); 1
turns it on for the listed controllers only and leaves it off on every other;
2 turns it on for every xHCI controller, at the user's own risk. The listed
controllers are a table in the xHCI adapter (`xhciAdaptRuleListed`,
`src/xhci/xhci_adapt.c`), by PCI vendor and device, data alone so that a row
adds a controller:

| Controller | PCI vendor:device |
|---|---|
| Renesas uPD720201 | 1912:0014 |
| Renesas uPD720202 | 1912:0015 |

The default is 1 (`RDCU_SET_XHCI_PACKET_ALIGN_DEFAULT` and
`RDCU_SET_XHCI_DOORBELL_READBACK_DEFAULT` keep the value 1; what 1 means
changed). An absent or invalid entry, an entry an older table does not supply,
and a found value above 2 all read as the default 1, as the other settings of
the table take their default when the host cannot use what it read, rather than
refusing the start (`RdcuStartXhciSetting`, `src/common/rdcustart.h`). A found
value above 2 is logged once per setting at each start, naming the setting and
the value (`xhci: RdcUsbXhciPacketAlign above 2, read as 1: 0x...`); an absent
entry is not logged. The xHCI core judges each setting at every start against
the PCI vendor and device the controller was created with (`RdcuCtlCreate`'s
identity, not `RDCU_START.Id`), and latches the outcome for that start in
`PacketAlign` and `DoorbellReadback`, which the engine reads as before. The
xHCI adapter reads the value from `RDCU_START.Settings` itself, through
`RdcuStartXhciSetting`. The shared layer of the UHCI, OHCI and EHCI cores keeps
the same value, 0 to 2, in its settings word (`USB_HC.Set`), which nothing
there reads. The judgement is in the core alone, so the DOS and Windows hosts
behave alike once each passes the twelve-entry table: a host passes the value
it found and does not interpret it. Until rdc-usb-dos adopts the twelve-entry
table (section 9), its start gives the version 5 table, so on DOS both rules
read 1 (on for the listed controllers only) whatever its settings file says;
the values 0 and 2 have no effect there, and parity with usb-windows is owed to
the DOS host. Read at start from the host's table like the other xHCI settings
(the usb-windows controller key and the machine-wide key; the DOS settings file
key and switch); the core logs a note at start when either rule is off for the
controller, by the value 0 or by 1 on a controller not listed. The three values
change no structure, index or table version: the contract stays 0.47. Contract
0.47 uses table version 6 with twelve entries. A start must supply at least the
version 5 table and its first ten entries. Both new entries default to 1 unless
the supplied version and count reach version 6 and twelve entries. The start
still requires the current contract version: the version 5 fallback covers the
settings table only. A host built to contract 0.46 fails the start until it
adopts 0.47 and rebuilds; the contract number is not relaxed. This is a change
of `src/include`, so rdc-usb-windows and rdc-usb-dos are owed the host side
(section 9). Wording shown to a user is a draft until approved.

## 9. Owed to the hosts

The contract is 0.47, settings table version 6, twelve entries.

* rdc-usb-windows: `src/wdm/ehci/rdcu_ehci_os.c` static asserts on
  `RDCU_SET_COUNT` and the table version; `src/vxd/msbv/rdcumsbh.c` (the
  ten-entry `def[]` table); `tests/host/test_hcddrain.c` and
  `tests/host/test_msbv_abort.c` (their table sizes); the WDM host's settings
  fill from the controller and machine-wide registry keys for ids 10 and 11
  (xHCI only); the Tree settings text and the INF documentation of the values.
  For the three values (question 1707): the fill passes any found DWORD to the
  core unchanged (it already does); the INFs and the installer write 1; the
  user documents (`docs/using/settings.md`, `settings.txt`,
  `settings-download.txt`), the installer's and the Tree's setting texts and
  ranges (0 to 2, with 2 at the user's own risk), and the wording drafts say
  0 off, 1 on for the Renesas uPD720201 and uPD720202 only, 2 on every xHCI
  controller. Wording shown to a user is a draft until approved.
* rdc-usb-dos: `src/include/rdcuho.h` (the contract `#error`); the handover
  settings state for ids 10 and 11 (`rdho_setting_state`, xHCI only), which adds
  24 bytes to `RDHO_SIZE` and so changes the handover, with the decision on
  `RDHO_VERSION`; `src/vxd/rdcuvxd.c` (the count check); `src/dos/rdcusvc.c`
  (the row assert); `src/dos/rdcusb-keys.txt` rows, `RDCUSBD.INI` regenerated
  by `gen-ini-template.py`, and the override switches. The two keys are
  `RdcUsbXhciPacketAlign` and `RdcUsbXhciDoorbellReadback` in `[RdcUsb]`,
  each with a switch that overrides the file. For the three values (question
  1707): the key and the switch pass any numeric value found to the core
  unchanged, as the usb-windows fill passes any DWORD, so that the core reads
  a value above 2 as 1 and logs it the same way on both hosts; the shipped
  `RDCUSBD.INI` sample, `rdcusb-keys.txt` and the switch help say what 0, 1
  and 2 do; Setup writes 1 or leaves the key out.

## 10. Questions for the maintainers

See question 1705 in the roadmap: answered (the recommended option (a); every xHCI
controller, on by default, a setting each). Question 1707: answered (each
setting 0 off, 1 the listed uPD controllers only, 2 every controller; default
1), which revises the scope of 1705.
