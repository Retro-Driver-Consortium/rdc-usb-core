# Record 0080 configuration queue endpoint readings

The queue's host model supplies three descriptor offsets in request order,
each with its own pipe handle and DCI. The fixture checks that the device
select precedes the opens and that Done receives the expected answer.
A refusal at the second open closes only the first pipe and
publishes zero live answers. The first DCI and offset remain available
for the host's reset bookkeeping, as in the previous Windows worker.
A refused alternate select reopens the old endpoints in DCI order and
reports both restored bits. Binding close chooses a matching deferred
entry behind a different binding's entry.

Step 4 already clears the entire Windows work record at PREPARE before
the short function-select branch writes First.Length and First.Malformed.
The early FINISH path therefore starts with zeroed entry feedback and no
owned pair array. The direct select-source service returns an empty source,
and its three unwritten Windows fields are removed. Describe recognizes
a queued reset-port request by its IOCTL. The Windows production build
compiles the adapter. The Windows host suites exercise the pure walk and
reply writers. They do not execute the IRP/PDO adapter's slot-offset
writeback or its gate and cancellation paths.

## Altered copies

Each copy of xhci_cfgqueue.c built with MSVC 6 and failed the host-model
suite by assertion.

| Change | Failed checks |
|---|---:|
| Open endpoints before selecting | 6 |
| Skip the rollback close | 2 |
| Shift the returned descriptor offset | 4 |
| Return the wrong DCI | 4 |
| Swap the first two returned handles | 2 |
| Skip reopening old endpoints | 3 |
| Replace rather than accumulate restored bits | 1 |
| Ignore the requested binding on close | 5 |

## Checks

- Core range comparison passed with 23 source files, 571 ranges and
  1996 edits. The whole-file comparisons passed with 105 source files,
  60 suite files and 37 RDCUQUAL files, with zero differences.
- The core built with NT4, Windows 2000, WDK 7.1 and Open Watcom.
  Each kit passed three link checks. The contract compile check
  passed 22 legs, including the xHCI header check with xhci_cfgqueue.h.
- test-usb.ps1 -Compiler msvc6,ow -Rebuild passed 308 legs, 154 per
  compiler. Each passed 16 stream grant checks, 495 queue checks,
  577 queue host-model checks and 1660 adapter checks.
- The part lists contain 411 entries and 576 state rows. The Windows
  inventory yields 409 observed entries and 574 observed state rows,
  all listed. RdcuXhciCfgCancelLocked, RdcuXhciCfgClaimableLocked and
  RdcuXhciCfgPendingLocked have no Windows source or object reference
  and leave list (b). Their declarations, like RdcuXhciCfgFlush's,
  remain at contract 0.32. The rules check passed for 215 source files.
- Windows arrival passed with 153 files, 1719 permitted regions,
  143 line rules and 1054 field-move sites, with zero differences.
  The manifest check passed for 300 rows. The four WDM images built.
  Imports matched the integration baseline for 13 binaries per flavour.
- Each surface scan read 52 driver objects and 74 core objects.
  Both architectures took 334 names in release and 429 in qemu,
  with zero unlisted. The amd64 scans used native objects.
  The state check covered 5581 accesses and 1178 distinct items
  with zero outside the part. IRQL covered 1145 functions in 34
  files with zero gaps. Fragment checks passed for 53 core and
  82 Windows fragments. Text checks passed for 879 core and
  1738 Windows files.
- Windows host tests passed 118 of 119 legs. test_cfgpure ran 383
  checks and test_sext ran 279 checks at each width. test_platxhci
  reproduced the existing staging NT-rule assertion. The settings
  check reproduced the three boot conversion findings for
  RdcUsbLendKeyboard, RdcUsbBootLateWaitS and RdcUsbBootKeysPending.

Guest readings are deferred to the final split regression set.
