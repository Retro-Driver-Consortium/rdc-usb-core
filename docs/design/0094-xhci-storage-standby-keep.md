# 0094. Keep xHCI storage across standby

Proposed implementation of the maintainers' decisions D3 and D4. This
record precedes code and test readings. Roadmap tasks 4.13 and 4.13-R.

## Decided

- D3 (maintainers): "Bulk-Only keep: default RdcUsbResumeKeepBot = 2
  (standby) on Windows XP through 10 (2000 already keeps its hibernation
  case and stays as it is; 98 SE and ME unchanged), with the SAME strong
  identity check as UAS, so UAS and Bulk-Only behave alike; the setting
  can still turn it off."
- Strong identity (maintainers): "keep only when the serial (VPD page
  0x80/0x83 where the device has them, else the USB serial string), the
  capacity (READ CAPACITY) and a hash of LBA 0 all match between the
  sleep and the wake; a UNIT ATTENTION with ASC 28h (medium may have
  changed) fails it." The UAS class driver's side is
  rdc-usb-function-drivers record 0078.
- D4 (maintainers): "Connect change after a SUCCESSFUL state restore (do
  it now): when the Restore State succeeds but a root port shows a
  connect change at the wake (e.g. VBUS cut in S3), keep the device
  through the same restore-and-keep path that today runs only after a
  re-initialization", with "the same identity checks deciding keep or
  re-enumerate."

The implementation choices below are decided under the maintainers'
standing instruction, using its recommended options. Question 1600
applies the same strong identity rule, including LBA 0, to fixed
(RMB=0) LUNs.

## 1. What asks for it

The X230 report records one Windows 7 S3 episode with xHCI98 3.6.0.0 and
selective suspend on. A saved controller state was followed by
re-initialization at wake. The UAS drive was refused with NOT_QUIET
and the Bulk-Only reader with FAULTED. Both old PDOs were surprise
removed and both drives enumerated again. The report shows the missing
UAS quiet declaration and the Bulk-Only fault verdict. The reason for
the missing declaration, the individual fault flag, and the cause of
Restore State failure remain undetermined from that reading. The
successful-restore case in D4 addresses a different path.

The inherited resume keep is xHCI98 3.6.0.0 design record 20,
sections 4.3.2-4.3.4 (Bulk-Only M9 and M18 are cited in
rdc-usb-windows's `src/wdm/rdcu_hcd_power.c` and `rdcu_hcd_ctl.c`).
Core record [0050](0050-xhci-orchestration.md) carried the enumeration
and replay, record [0079](0079-bulk-only-machine.md) moved the
Bulk-Only latch and medium check, and record
[0082](0082-remaining-features-combined.md), section 2, records the
work order, request fences and client-state observation. This record
changes their sleep capture, medium verdict, default and wake trigger.
rdc-usb-windows record 0001, question Q7, records the setting's arrival
and INF ownership. Record 0053 records the older WDM defaults.
The source names below refer to the core and Windows trees at the start
of the 0.1.2.0 work.

## 2. Bulk-Only identity

**Capture while powered.** In the adapter's accepted suspend
(`xhciAdaptPowerSuspend`), on the serialized work sequence, after the
host has quiesced its class power path and set the sleep class, capture
eligible Bulk-Only root devices before publishing ResumePhase=PENDING,
before HcdPollRevoke and XhciSuspControllerDownLocked, and before the
suspend quirk, controller halt and Save State. The disk class may
already have stopped a fixed disk. Do not issue START UNIT. If a
capture command reports NOT READY with ASC 04h, use the distinct BOT
stopped-drive reason except for ASCQ 01h (becoming ready), which keeps
its bounded retry policy. Reset the capture reason for each sleep,
even when the next capture is skipped. Keep the controller able to
retire the probe's transfers while capturing. Windows calls this from `hcdSuspendSettled`
with the power gate held. The gate serializes work. Under the
controller lock, check the single-LUN BOT shape, transport state, idle
core queues, host request-idle service and absence of a pending
cycle or re-presentation. Take the admission fence and mark the
capture in progress in that hold. Pause ordinary pipe publication and
block ordinary configuration and transport work for the candidate.
Only the internal BOT probe can publish to those bulk endpoints during
capture. A competing client admission, even if it retires before the
next check, invalidates the capture. No serial or controller hold
spans a command, wait or callback.

The existing `XhciBotLatch` in `xhci_botctl.c` records `Bot.Cap` into
`BotRecorded` during `hcdResumeInvalidate`. That decision is after the
old transport may already have been destroyed by HCRST. Reuse its
atomic idle checks and admission invalidation to establish the sleep
fence. Read the identity on the live slot outside the lock, then
publish it only under a fresh hold that confirms the fence, idle
queues, device and connection generation, and retirement of the
internal transfer. Take fresh capacity at both ends with the core's own commands. Store the completed identity
with the device and tag it for this sleep. The wake decision consumes
that capture once and rechecks eligibility. It cannot replace the
capture with a wake-time sample or a prior sleep's tuple.

Use the existing command and readiness bounds (5 s per command and
10 s for becoming ready) within one 15 s budget shared across the
controller's sleep captures. Stop probing when the budget expires and
refuse keep for uncaptured candidates when replay is required. A
missing tuple alone leaves an otherwise healthy device on the normal
successful-restore path when its connection did not change.
Cancellation or timeout with hardware ownership outstanding taints
scratch and makes the device unkeepable. During capture do not request
a controller reset. Keep scratch quarantined until hardware ownership
is proved retired. If a failed command
leaves transport state uncertain, keep it fenced for recovery or
departure, including after a successful controller restore. Retire
the episode's captures and fences on normal unchanged-port wake,
keep or drop, failed resume, stop and withdrawal. Release healthy
pipes on the ordinary wake when no replay is needed.

**Serial and medium.** `hcdRkeepFlags` uses a successfully read,
nonempty `SerialId` and `hcdSerialUnique` through
`XhciEnumKeepSerial`. `XhciEnumResumeKeep` requires that flag for
storage. At replay compare the USB serial again and recheck uniqueness
at reopen. This bus identity is required even when a SCSI identifier
is present. Use the following identity rule in both Bulk-Only and UAS:

- Read supported VPD pages (00h) first and skip unadvertised pages.
  Choose VPD 80h if advertised and its serial is non-blank (zero
  length, all spaces or all NUL is absent), else VPD 83h if advertised
  and non-empty, else the USB iSerialNumber string. Bound the USB read
  by the phase deadline. If the maximum control size is below the
  descriptor's bLength, fail rather than compare a prefix. Sleep and
  wake must choose the same source and match its bytes. Without a
  serial identity, refuse keep.
- Match last LBA and block length. Compare CRC-32 (IEEE 802.3,
  reflected, init/xorout FFFFFFFFh) over the bytes of LBA 0 followed
  by the block length as four big-endian bytes. Refuse a block length
  over 4096 bytes.
- Compare the INQUIRY RMB bit. Fixed LUNs use the same rule.
- UNIT ATTENTION ASC 28h at any point of the wake check fails it.
  Read past ASC 29h within the existing retry limits.
- With no medium at both points, retain only a matching serial
  identity and RMB. A change between empty and present fails.

Bulk-Only requests up to 255 bytes per VPD page. If an optional
identifier page fills that allocation and declares more than 251
payload bytes, skip it and try the next serial source in order.
The supported-page list must fit, since a partial list cannot tell
which sources were advertised. A malformed response, an unexpected
short read or an unexplained I/O failure fails the sample. A clean,
retired unsupported EVPD command permits fallback. A retired USB
serial request that stalls means the identity is unavailable. On a
successful restore without CSC, finish the capture, release its
pauses and leave EP0 to normal halt recovery. A timed-out request
that can still own scratch continues to require departure. Recover a BOT data-phase STALL on the internal pipe with
CLEAR_FEATURE(ENDPOINT_HALT), Reset Endpoint and Set TR Dequeue while
fenced and within the phase budget. Follow the XhciBotClearHalt latch
rules and validate the CSW and sense before treating optional EVPD as
unsupported. An unrecoverable command leaves the device unkeepable.

Issue TEST UNIT READY and REQUEST SENSE with the existing bounds
for ASC 29h and becoming ready. Use READ CAPACITY (10) and fall
through to READ CAPACITY (16) on the saturation sentinel. READ (10)
reads one block at LBA 0. Require a positive block length, a good CSW,
the full block and zero residue. Empty readers have a distinct record
kind without capacity or CRC.

**DMA scratch.** The observer stash in `xhci_bot.h` is 32 bytes per
machine. Keep it that size. `hcdBotCommand` uses DMA scratch and only
borrows the stash size as a length limit. Today its data starts at
512, its CSW at 1024, and `hcdBotXfer` bounds the transfer to the
4096-byte control slice. A 4096-byte data stage therefore needs new
placement. Use the full existing control slice as data and reserve a
64-byte BOT command/status tail in the same common DMA allocation
after the hub report slices, with space for the 31-byte CBW and
13-byte CSW at separate offsets. Keep the EP0 and hub slice limits.
Bound each phase to its own slice and validate the physical byte
range before publishing it. Reuse the serialized scratch/taint rules
in both directions of the power transition. Parse or hash the data
after CSW validation and before the next command overwrites it.
Keep only identity metadata per device. Enlarging the observer stash
would add memory to every device and would leave the DMA overlap.

## 3. Setting and host selection

Make `XhciBotKeepDefault` take an explicit host policy rather than
the current `isW2k` bit. It returns 0 for the legacy off policy,
`XHCI_BOT_KEEP_HIBERNATE` (1) for the Windows 2000 policy, and
`XHCI_BOT_KEEP_STANDBY` (2) for XP through 10. Windows identifies the
policy in `hcdReadValues` in `src/wdm/rdcu_hcd_ctl.c`, using the NT
test and WDM version. Windows 2000 has WDM 1.10 and lacks 1.20. On
the NT path, use 1.20 availability for XP and later in the supported
range. 98 SE and ME take the non-NT off policy even if their WDM
layer answers a version query. The adapter's off implementation of
`HcdCtlStartSettings` (`xhci_adapt_off.c`) passes off for a
contract-only host and keeps its current default.

Use the strong check whenever Bulk-Only keep is active, including
Windows 2000 hibernation and any explicit 98 SE/ME mask. There is no
identity-policy switch and no change to the headers in src/include.
An explicit DWORD is masked as today, with 0 disabling Bulk-Only
keep and 1, 2 and 3 selecting the existing sleep classes. An absent
or mistyped value uses the selected default. RdcUsbResumeKeep still
gates the entire feature.

rdc-usb-windows record 0128 covers the product work. Record 0127
covers the guest rig. Set Xhci.BotKeepOff.AddReg to 2 in
src/wdm/rdcuxhci.inf (XP and later x86) and the corresponding
XP x64 and later section in src/wdm/rdcuxhci-amd64.inf, including
the default comments. The Windows 2000 and 98 SE/ME sections retain
1 and 0 respectively, and rdcuxhcw.inf retains its older-host
defaults. Update hcdReadValues and its comment in
src/wdm/rdcu_hcd_ctl.c, inst_keepbot_default and the Setup question
text in src/installer/rdcu_inst_core.c (seeded machine-wide by
keepbot_seed in rdcu_inst_eng.c) and the defaults in
src/tree/rdcu_tr_set.c. Record 0128 covers the Setup and Tree tests.

Retain NOCLOBBER. Fresh installs get the new default and existing
values including 0 from 0.1.1.0 survive upgrades. Document this in
docs/using/settings.md and the release notes, including how to set
RdcUsbResumeKeepBot to 2. Migration of older defaults remains a
maintainer question. The same documents explain which unchanged,
eligible devices can be kept and say that selective suspend does
not help across standby. Selectively suspended or wake-armed devices
are refused with WHY_SUSPENDED.

## 4. A connect change after a successful Restore State

`XhciResumeController` in `xhci_init.c` increments
`Quirk.Restores` only after Restore State, controller run and root
hub initialization succeed. Restore leaves root-port state outside
the saved image (xHCI specification section 4.23.2). The root hub
initialization marks ports for inspection. Today the adapter
(`xhci_adapt.c`, `xhciAdaptPowerResume`) sets `ResumeKeepReady`
from slot invalidation and `HcdEnumService` enters
`hcdResumeInvalidate` only on that path. Ordinary root-port
inspection acknowledges CSC and handles disconnect and arrival.
`hcdLinkKeep` covers SuperSpeed SS.Inactive or Compliance recovery
and keeps its existing trigger.

On the successful restore branch with no slot invalidation, capture
CSC from readable PORTSC on managed root ports with an existing
device record, before ordinary inspection consumes the change. Tag
each candidate with this resume and the existing record/connection
generation. A first sample with CCS clear is allowed into the
existing bounded reconnect wait. A failed read is left to the
existing recovery path. If keep is enabled, publish a one-shot
per-port pass through `ResumePortReady` and set `ResumeKeepPending`
before releasing the power gate. Reserve `ResumeKeepReady` for a
successful re-initializing resume's slot invalidation. Fence new client publication on the selected records
while the pass is pending, including while an earlier port is
being restored. Work takes the pass before ordinary inspection. Use
`hcdRkeepFlags` and `XhciEnumResumeKeep` to apply exactly the re-initialization path's eligibility and identity
rules, including its rules for non-storage devices. Revalidate the record and generation
under the work sequence and use the current episode's BOT capture
or UAS quiet mark. A refused candidate follows ordinary port
departure and enumeration using the captured change, even if
another reader has since acknowledged CSC. Empty ports and ports
without CSC follow normal inspection. Hubs and their children stay outside
resume keep. A changed root hub-device port and its subtree follow
ordinary teardown and enumeration.

Give each admitted port a local preparation step before calling
`hcdRkeepRestore`. Fence client admission and pause publication on
that device. After a successful Restore State its old slot is live.
Disable that slot and prove completion before clearing its DCBAA
entry, draining or resetting its rings, releasing its mappings or
zeroing its slot association. Reuse the proof in the normal Disable
Slot path and retain the device record and its presentation. After
proof, quiet and settle its pipes, reserve the surviving ring
indices under that port's temporary `ResumeRef`, and detach the
old slot mapping. Keep those indices continuously owned until
`hcdRkeepRestore` rehomes them on the new slot. A refused or unproven
disable goes through existing departure, quarantine and recovery
according to slot ownership. On this path there is no controller-wide
slot or hold sweep, no pool reset and no teardown of a sibling port.
The invalidate-and-keep pass retains its existing HCRST proof and
ring-claim ordering.

Use the common restore to wait for connection, reset, verify speed
and link rank, enable and address the new slot, and reread the full
device and saved configuration descriptors and USB serial. Reset
and acknowledge the original change before identification. A fresh
connection or enable change after acknowledgement fails replay.
Rebuild configuration, alternate settings and the pipes. For
Bulk-Only, replay held and check the medium before reopening. For
UAS, require the class driver's quiet declaration for the sleep
(`WHY_NOT_QUIET` on absence). Advance `ResumeEpoch` on a
successful bus keep as after re-initialization. The UAS class
driver checks its wake identity before releasing held class I/O, or
fails it and cycles the port under function-drivers record 0078.
The Bulk-Only reopen keeps the serial-then-controller lock order
and the final admission, uniqueness and port checks. A failed
restore drops the old presentation and hands the port back for
normal enumeration. A later port change is processed normally.

Keep the resume phase and quiet marks valid through the pass.
Clear the pending indication and expire the marks after all
selected ports are settled or abandoned to containment. Windows's
existing bounded D0 wait outside the power gate covers this pass
too. The per-device fence still protects a candidate if that wait
expires. Any slot invalidation cancels the local pass. It closes
admission on each fenced root device, clears the port's candidate
and releases only the pause owned by that fence. Recovery HCRST
then follows ordinary invalidation and departure, including DMA
containment when needed. A terminal resume, detach or stop consumes
pending state through its cleanup.

A selectively suspended or wake-armed device remains ineligible
for standby keep. `hcdRkeepFlags` sets SUSPENDED on non-active
selective-suspend state, firmware wake arm or the host's suspended
client observation, and `XhciEnumResumeKeep` returns
`WHY_SUSPENDED` for that flag if an earlier refusal did not apply.
The FAULTED veto remains for gone, stuck, abandoned, fatal, held,
releasing or frozen records and existing pipe pauses unrelated to
this episode's own fence. D3 and D4 preserve the remaining
eligibility and fault rules.

## 5. Tests and readings

- Extend `test_xhci_botctl` and `test_xadapt_bot` with scripted
  sleep and wake data through the actual latch, transport and reopen.
  With matching serial and capacity, change the last byte of a
  4096-byte LBA 0 and require a drop. Require a matching 4096-byte
  block to keep. Include the shared 0078 vector of the ASCII bytes
  "123456789" and a block length of 9, followed in the CRC input by
  00 00 00 09. These cases expose the old capacity-only verdict and
  command limit. Cover a matching 512-byte block, other valid lengths,
  oversized blocks, serial source and identifier changes, VPD absent
  with USB fallback, malformed or truncated VPD, short or failed
  READ, both empty and empty-to-present in either direction. Verify
  that ASC 28h fails even if a later retry would have matched, and
  that reset UA 29h still retries within its bounds. Check that new
  capture occurs while powered before the halt, cancellation and
  admission cannot publish a stale tuple, and a delayed DMA
  retirement keeps scratch quarantined without a suspend-time reset.
  Cover a stopped fixed disk with its distinct refusal, VPD 80h STALL
  with recovery and USB serial fallback, an oversized VPD 83h page
  with USB serial fallback, a stalled USB serial request with no
  CSC, and the recovered data-phase STALL before sleep that leaves
  BOT eligible. The reporter's FAULTED
  flag remains unexplained. Check Windows 2000 default 1, XP through
  10 default 2, 98 SE and ME default 0, and explicit 0.
- Drive `test_xhci_enumctl` and `test_xhci_adapt` through successful
  Restore State with all slots intact and CSC on one of two active
  root ports. Demand old-slot Disable Slot proof, shared replay,
  preservation of the same presentation and a new resume epoch
  only on that port. The baseline replaces its presentation. Verify
  the unchanged port's slot, rings, epoch and queued I/O, including
  release of any BOT capture pause. Invalidate the slots through
  recovery before the local pass and verify the port fence is
  released, the device departs without replay and D0 can complete.
  Compare the resume HCRST case with the same fixture. Cover temporary
  CCS clear, still absent at the deadline, changed device or serial,
  a serial twin, new CSC/PEC during replay, live-slot disable
  failure with pinned ownership, absent quiet declaration, failed
  medium check, SUSPENDED, hub subtree, off setting and a CSC
  outside the resume pass. Demonstrate the new assertions against
  the pre-change paths or altered copies that bypass the checks.
  Run the host suites on the supported toolchains with zero warnings.
- Read the released baseline and the integrated change with
  rdc-usb-windows `tests/guests/power`. Run the eight Windows 7 S3
  legs with forced re-initialization and
  `--uas on|off`, `--keepbot 0|2`, `--ss 0|1` in combination.
  Add `--keepbot absent` to exercise the driver default and verify
  fresh INF installs separately. Confirm actual UAS binding, sleep,
  wake and the re-initialization trace. Compare the old uncached
  handles on both transports, PRUN paging and reads from the UAS
  volume, fresh I/O and the keep/refusal and PDO removal logs where
  available. Predict a keep for either unchanged, eligible medium
  under its enabled policy. An enabled selective-suspend setting
  alone does not establish `WHY_SUSPENDED`. Check the actual
  suspend/arm state. In XP repeat a standby keep and explicit-off
  fallback and verify the default. Run a Windows 98 SE xHCI storage
  and power sanity leg for the legacy off default and fresh I/O; call
  out any unavailable sleep path. Retain the Windows 2000
  hibernation regression reading with its existing policy. The current
  rig lacks an XP --uas leg and UAS without a SCSI serial option.
- Read D4 with a state-save/restore-capable fixture that records a
  successful Restore State without HCRST and injects a root-port
  connect change while asleep. Compare the retained old handle on
  the same medium with normal enumeration on a changed medium or
  missing device. Check a live sibling through both. The forced
  re-initialization grid exercises D3; D4 requires this separate
  observation. Use the guest queue for emulator readings and
  record only observed legs in `docs/testing/`, identified as
  emulator readings when applicable.
