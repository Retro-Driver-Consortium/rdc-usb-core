# Record 0080, step 1: stream grant

Host-only readings. No guest or real-machine reading was made.

The argument-only rule moves from the host's XhciUsbdxGrantCheck to
XhciStreamGrantOk in xhci_stream.c/.h. Pinned xHCI98 source coordinates are
src/xhci_usbdx.c 353-362 and src/xhci_usbdx.h 262, commit
044021d0178de83f8c6b0818bc3aa1ecc10cc2f5. The range map also takes over the
comparison of the two existing stream units, preserving their whole source
ranges. Windows loses the helper, its declaration and HcdStreamsGrantOk.
Core open calls the rule before building allocations. List (a) loses
HcdStreamsGrantOk and its off definition. Lists (b)/(c) lose no row: host
stream transactions still use them. No contract header or minor changes;
the contract remains 0.25.

The two comparison readers now gather range fragments, including the
companion core's fragments when the Windows check reads its move map.

## Readings

- ranges.py check --map scripts/arrival/hcd-ranges.json: 19 source files,
  428 ranges, 1790 edits, 0 source failures; destinations 0 differences.
- strip_compare.py: 105 files, 400498 code tokens, 88 permitted regions
  (81 adaptations), 50 range destinations, 0 differences.
- Part-list check: 461 entries and 797 state rows, all held to source.
- check-rules.py: 200 files, no rule failures; the existing stdarg.h
  exception remains pending. The part lists are held to the source.
- build-usb.ps1: success with NT4, Windows 2000, WDK 7.1 and Open Watcom;
  all four contract image links pass. Existing warnings remain.
- Final focused test-usb.ps1 run, a temporary copy filtered to six suites,
  with -Compiler msvc6,ow -Rebuild and a separate output directory:
  12 successful legs, 0 failures. Per compiler: test_xhci_streamgrant
  16 checks; test_stream 329; test_xhci_adapt 1512; test_x98_cfgdeq 33;
  test_x98_resetorder 50; test_xhci_cfgctl reports all passed.
- The grant suite covers zero, overgrant, equality, partial grant, short
  exact grant, nonzero exact and 32-bit boundaries. The configuration suite
  checks refusal before allocation, pause or hardware work.
- Five altered copies, built with MSVC 6: accepting zero (2 failures),
  overgrant (3), short exact (3), requiring equality for partial (2), and
  allocating before grant refusal (2). Every altered executable exits 1.
- Initial build/test attempts exposed a missing contract-type include and
  an assertion about the deleted off stub. Both were corrected before the
  final focused run. A broader run begun before that cleanup is not a
  successful full-suite reading: it recorded 277 successful legs and the
  one obsolete MSVC adapter assertion build failure, corrected in the final
  focused run.
- Optional strip comparison and part-list self-tests could not create
  nested scratch directories: access denied with TEMP and TMP set to the
  lane scratch temporary directory. These are not successful self-tests.

## Remaining work and dependency

Step 2 was parked after this step 1 reading. Section 5 requires records
0076-0079 and 0081 first. At the time of the reading this branch had
contract 0.25 and lacked RdcuSvcDevRequestsIdle, xhci_botctl.c and
RdcuXhciStageConfigure. The production Windows slow worker still owns
configuration processing. With the prerequisites integrated, the queue
takes contract 0.32. Steps 2-4 and final emulator readings remain.

## Step 1 follow-up on the integrated branches

The Windows test suite drops the empty test_grant_check function and its
call from test_usbdx.c. The core's test_xhci_streamgrant covers the grant.
No driver function or xHCI part row changes in this follow-up. The built
contract is 0.31.

- The core build and contract links pass with NT4, Windows 2000, WDK 7.1
  and Open Watcom. The range comparison covers 23 source files, 547 ranges
  and 1938 edits with 0 failures. The source, host-suite and RDCUQUAL
  whole-file comparisons cover 105, 60 and 37 files with 0 differences.
- test-usb.ps1 -Compiler msvc6,ow -Rebuild passes 304 compiler/suite
  legs with 0 failures, 152 per compiler. Each runs 16 stream grant
  checks and 1665 xHCI adapter checks.
- The core rules check covers 213 files and the part-list check covers
  415 entries and 579 state rows. Both pass.
- Windows arrival covers 153 files, 1717 permitted regions and 143 line
  rules with 0 differences. All four WDM images build. The import check
  and comparison with the integration baseline cover 13 binaries per
  flavour with 0 differences. The EHCI imports are from the integration
  build already on disk.
- Each WDM surface scan covers 52 driver and 73 core objects with 0
  unlisted names. Both architectures take 345 names in release and 440
  in qemu. The amd64 scan uses separately rebuilt native objects. The
  state check covers 5681 accesses and 1192 distinct items, 0 outside
  the part. IRQL checks 1153 functions with 0 gaps.
- The Windows host run passes 118 legs, including test_usbdx with 79
  checks. One leg fails. At the integration head, test_platxhci still
  expects hc->Core->StageNt and rdcu_hcd_stage.c writes hc->StageNt.
  The settings check reports the same three boot conversion findings
  as at integration. Fragment and text checks pass in both repositories.

Step 2 still awaits record 0077, one of the prerequisites in section 5.
Record 0080 assigns the queue contract 0.32 after the integrated 0.31.
No guest or real-machine reading was made.
