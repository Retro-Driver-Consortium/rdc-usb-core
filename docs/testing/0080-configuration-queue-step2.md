# Record 0080, step 2: typed configuration queue boundary

The new executor runs in the host suites. The Windows driver continues to
serve production requests through HcdCfgSlowRun. This step builds the
core's ready and deferred queues, release and dispatch sequence,
contention, withdraw and flush entries, and Windows' preparation,
cancel arbitration, writeback and completion adapters. The production
scheduler changes in step 3. The contract is 0.32. List (a) gains
RdcuSvcXhciCfgPrepare and RdcuSvcXhciCfgDone. List (b) gains nine entries.
Both lists retain their preceding rows. List (c) stays at 579 rows.

## Core readings

- build-usb.ps1 covers the NT 4.0 and Windows 2000 kits, WDK 7.1 and
  Open Watcom. All three link checks pass for each kit with zero
  names outside the contract or expected partial-link inputs. The
  complete xHCI link resolves the queue's seven adapter references.
- tests/compile/build-contract.ps1: 22 compile legs across five kits.
- test-usb.ps1 with MSVC 6.0 and Open Watcom: test_xhci_cfgqueue
  335 checks per compiler and test_xhci_cfgqueue_host 243. All 308
  compiler and suite legs pass.
  test_xhci_cfgctl passes, test_xhci_adapt passes 1665 checks per
  compiler, and test_xhci_streamgrant passes 16 checks per compiler.
- The queue model covers ready order, deferral and restoration,
  deferred-first flush, contention, release debt, recovery put-back,
  shutdown admission and a recursive worker attempt. The host model
  covers pre-publication cancellation, binding close, a cancel-owned
  entry during flush, and completion after the gate opens. A competing
  request waits behind the gate while an owed release removes its pipe.
  The test changes the composite record before dispatch and mutates
  the source after the copy. It also distinguishes the host pre-walk
  refusal from the direct carrier's selection call.
- Nineteen altered copies built with MSVC 6.0 fail the queue suites by
  assertion. The changes reverse the resume or flush order, change
  stream, deferred or clear-stall contention, omit deferred pending
  work, allow recursive work, ignore scratch or post-release failure,
  lose held debt or an interface settlement, omit opening the gate
  on put-back, steal a cancel-owned entry, leave a withdrawn token
  queued, complete behind the gate or under the lock, borrow the
  composite descriptor, resolve the pipe before the release, or ignore
  the pre-walk refusal.
- The pinned range check covers 23 source files, 547 ranges and 1939
  edits, with zero failures. The source and host-suite whole-file
  comparisons cover 105 and 60 files with zero differences. The
  RDCUQUAL comparison with its own rename map covers 37 files with
  zero differences.
- The rules check covers 215 source files. The part check covers 424
  entries and 579 state rows. The fragment check covers 53 fragments.

## Windows readings

- The arrival comparison covers 153 files, 1718 permitted regions and
  143 line rules with zero differences.
- build-wdm.ps1 builds x86 release, x86 qemu, amd64 release and amd64
  qemu. In that order, rdcuxhci.sys has 272, 274, 0 and 12 warning
  lines. The import check compares 13 binaries per flavour with zero
  differences against the integration baseline, including the EHCI
  image already on disk.
- The four surface scans each read 52 driver objects and 74 core
  objects. They find 347 names in release and 442 in qemu on each
  architecture, with zero outside the part. The amd64 surface scans
  use a separate native object build. The state check covers 5714
  accesses and 1192 distinct items, with zero outside the part. The
  IRQL check covers 1162 functions with zero gaps.
- The Windows host run passes 118 of 119 legs. test_cfgpure passes 383
  checks on each architecture and test_usbdx passes 79 checks. The
  remaining leg repeats the integrated baseline's test_platxhci
  failure at its staging NT-rule assertion. check-settings.ps1
  repeats the baseline's three boot conversion findings.
- The Windows host suites covered the existing configuration and
  streams ABI helpers. They did not execute the new Windows
  PREPARE or Done adapters. The altered copies exercised the core queue
  and its host model.
- The fragment check covers 82 fragments. The manifest check covers
  300 rows. The text checks cover 876 core files and 1738 Windows files.

Guest readings are deferred to the final split regression set.
