# Record 0081, step 4: staging ownership and the final xHCI part

The core's stop already drains staging. A refusal in the controller start
sequence now drains staging after the controller's timers shut and before
the core returns to the host. Failure to allocate the controller block
after staging admission opens also drains in the start entry. A host
failure before the core start call or a refusal to open staging admission
leaves no staging pass to join. Windows closes deferred
delivery after the core's stop or failed-start return. It keeps its
controller-timer join, map drain, and post-release staging resource
cleanup in the same order.

The Windows release loses its one XhciStageDrain call. XhciStageDrain and
XhciStageRun leave the xHCI part entry list and remain core routines. The
off definitions of HcdStageDpcsInFlight and hcdStageKick and their old
declarations, including HcdStageDpcDone, are gone. Contract 0.30 and the
715 state rows carry forward. Windows still reads Staging for DMA and
request teardown decisions and uses XhciStagePages and XhciStageLedgerFits
for its DMA accounting.

## Host checks

- The controller suite checks all four failed-start paths. The controller
  timers shut before one staging drain, with deferred delivery still open
  and no controller lock held. Memory goes back or stays kept at release.
  The adapter suite checks the controller-block allocation refusal, the
  controller's failed start and the restart after release.
- MSVC 6.0 and Open Watcom 2 passed 148 host-test legs each through
  `scripts/test-usb.ps1`, 296 total. Per compiler the adapter passed 1636
  checks and the Bulk-Only adapter passed 513. The Bulk-Only suite now
  restores the runner's wrapped entry name after including the adapter
  suite, which resolves the two link failures recorded in earlier steps.
- The core build completed on NT 4, Windows 2000, WDK 7.1 and Open Watcom.
  The complete xHCI link had 54 service names and 0 names outside the
  contract on each kit.
- The core range check covered 19 source files, 517 ranges and 1913 edits
  with 0 failures. The whole-file check covered 107 files, 403156 code
  tokens and 88 regions with 0 differences. Core rules checked 208 source
  files and the part lists held 420 entries and 715 state rows.
- The Windows comparison covered 160 files, 579221 code tokens, 1538
  permitted regions in 79 files and 144 line rules with 0 differences.
  It accounted for 283 moved ranges. The manifest check matched 308 rows.
- The four Windows images built against the paired core working tree, in
  x86 release, x86 qemu, amd64 release and amd64 qemu order with 270, 272,
  0 and 12 warning lines. Imports for 12 binaries per flavour were within
  their lists. On each architecture the surface check read 351 release
  names and 445 test-flavour names, with 0 unlisted. The amd64 surface
  used the native-object builds. Regeneration from the surface and state
  inventories confirmed both retired rows. The state check read 6014
  accesses and 1329 distinct fields by kind, with 0 outside the part.
  The IRQL check covered 1158 functions in 34 files with 0 gaps.
- The settings check reports the same three inherited findings as step 3.
  The allowance rows for RdcUsbUasFastReset and RdcUsbUasNoAtaPassThrough
  are stale. RdcUsbPrinterResetOnCancel has a writer but no reader.
- Core and Windows fragment checks gathered 46 fragments across 13 shared
  lists and 61 across 12 respectively. List checks accounted for 97
  ticked tasks in core and 164 in Windows. Text checks covered 844 core
  files and 1707 Windows files.

Guest readings are reserved for the split regression.
