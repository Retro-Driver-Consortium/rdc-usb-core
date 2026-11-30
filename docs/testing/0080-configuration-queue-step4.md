# Record 0080 step 4 configuration drain

The core's HcdIoDeviceDrain marks the device gone and flushes the
door before passing the configuration queue its removal or
unreadable-containment disposition. The queue takes that device's
deferred tokens before its ready tokens, leaving a cancel-owned
token with its host cancel routine. Done follows the unlock and
precedes transfer drain and reference waiting. For an unproven
Windows stop without staging, HcdCfgFailDevice still settles the
kept device's transfers. Windows still flushes slow requests once
after the controller stop returns, with the shutdown status and
completed count used by the stop log.

The pinned call at src/hcd_io.c:3340 reaches XhciCfgQueueFlushDevice
in src/xhci/xhci_cfgqueue.c. No new pinned range moves. The Windows
HcdCfgFlushDevice body and declaration, the core's off definition
and the list (a) row are gone. List (b) drops the unused Windows
reach to RdcuXhciCfgFlush and keeps the all-device entry. List (c)
keeps all 576 rows. The queue's public result comment documents
selection and stream handle indices and the negotiated flags.
The contract stays at 0.32.

Windows zeroes its configuration work record at every PREPARE,
including an early refusal of a short function-selection entry.
The composite reference takes PdoListLock, and pipe preparation
takes the controller lock for the ownership lookup. Neither lock
is held across result delivery. Queued reset and abort reject a
default-pipe identity. The private streams adapter writes the grant
and negotiated flags and clears stream zero and the unused tail.
It preserves the private request's status mapping and the output
fields for close and refusal.

## Core readings

- The pinned range comparison covers 23 sources, 571 ranges and
  1996 edits with zero failures. The three whole-file comparisons
  cover 105 source, 60 suite and 37 RDCUQUAL files with zero differences.
- build-usb.ps1 passes all three links with each of the four kits.
  Each link reports zero unexpected unresolved names. The contract
  header check passes 22 compile legs.
- test-usb.ps1 passes 308 legs with MSVC 6 and Open Watcom. Each
  compiler passes 494 queue checks, 414 queue host-model checks,
  1660 adapter checks and the device-gone suite. The new cases check
  drain before reference waiting, the unreadable disposition for the
  selected device, shutdown of the remaining device, default-pipe
  refusal and composite copy length, ownership and refusal.
- The rules check covers 215 source files. The regenerated inventories
  give 409 observed names and 574 observed state rows, all listed among
  414 entries and 576 state rows. The retired row is absent.
  The fragment check covers 53 fragments and the text check 878 files.

## Windows readings

- Arrival covers 153 files, 1720 permitted regions, 143 line rules
  and 1054 field-move sites with zero differences. The manifest
  check covers 300 rows.
- build-wdm.ps1 passes for x86 release, x86 qemu, amd64 release and
  amd64 qemu. The warning line counts for rdcuxhci.sys are 272, 274,
  0 and 12 in that order. The import check and exact comparison to
  the integration baseline cover 13 binaries per flavour with zero
  differences.
- Each surface scan reads 52 driver objects and 74 core objects.
  Both architectures take 334 names in release and 429 in qemu,
  with zero unlisted. The amd64 scans use native objects.
  State covers 5588 accesses and 1185 distinct items, with zero
  outside the part. IRQL covers 1145 functions in 34 files with
  zero gaps. Fragments cover 82 and the text check covers 1738 files.
- The host run passes 118 of 119 legs. The private-stream reply
  writer runs in test_sext with 279 checks at each width, covering
  partial and full grants, status mapping, stream zero and the
  unused tail. test_cfgpure passes 383 checks at each width.
  test_platxhci repeats the staging NT-rule assertion, and the
  settings check repeats the three boot conversion findings for
  RdcUsbLendKeyboard, RdcUsbBootLateWaitS and RdcUsbBootKeysPending.
- Seven altered copies fail by assertion. They flush all devices
  in the per-device path, drop the unreadable disposition, accept
  the default pipe, borrow the composite bytes, leave stream zero
  or the unused tail, or return the wrong resource failure status.

Guest readings are deferred to the final split regression set.
