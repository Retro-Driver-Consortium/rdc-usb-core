# Retry burst integration at contract 0.27

Record 0078 was combined with record 0076's contract 0.26 changes. The
retry entries and services are 0.27; the poll and timer entries remain 0.26.
The adapter lifecycle suite retains both records' cases. The host's timer
application worker uses the core's policy and application reports.

The environment was scripts from E:/rdc-usb-scratch/split211/env.ps1, with
TEMP and TMP set to E:/rdc-usb-scratch/split211/tmp. Python checks that make
private temporary directories used the scratch runtime wrapper to create
ordinary directories; the default private-directory ACL failed in this
execution environment. The manifest refresh command's self-test could not
replace its temporary files here. Hashes were instead generated from the
effective manifest rows and checked independently after the changes.

## Core readings

- build-usb.ps1: nt4, w2k, wdk71 and ow passed; 113 table rows,
  451 successful compile cells and one Open Watcom NT-kit cell not applicable;
  all three link checks passed for each of the four kits. The table counted
  108 warnings.
- test-usb.ps1 -Rebuild: all 142 MSVC 6 suites and all 142 Open Watcom
  suites passed, no failed suites. Build warning counts were 3 and 192.
- ranges.py check on hcd-ranges.json: 17 sources, 465 ranges, 1872 edits,
  0 failures. The combined controller body is represented by the existing
  range replacement, retaining both the timer and retry calls.
- strip_compare.py: src 107 files, 403156 code tokens, 0 differences;
  tests 60 files, 718726 code tokens and 273 script lines, 0 differences;
  RDCUQUAL 37 files, 95375 code tokens and 531 script lines, 0 differences.
- xhci-part-lists.py make and compare: 441 entries and 760 state rows,
  held to source and identical to the generated inventories. Each of the
  four surfaces read 52 driver objects and 70 core objects; release took
  375 names and qemu took 466 names on each architecture. The amd64 build
  was also run with FORCENATIVEOBJECT=1 to read native COFF symbols.
- check-rules.py: 205 files, no rule failures; the existing stdarg.h
  pending exception remains listed.
- gather-fragments.py check: 40 fragments of 13 shared lists, all gather.
- Arrival hashes: 5 effective manifests, 212 rows, 0 stale hashes.
- check-text.ps1: ASCII and CRLF passed. The final count includes this
  integration record and is in the execution log.

## Windows readings

Against E:/rdc-usb-wt/split211-c0078:

- arrival.py check: 160 files, 583771 code tokens, 1513 permitted regions
  in 79 files, 143 line rules, 0 differences; 17 moved sources and 254
  moved ranges. Field moves: 11 entries, 238 fields, 1344 sites in 20 files.
- arrival.py self-test: 0 failures, including the added sibling-core map
  case with its own source and range fragment.
- build-wdm.ps1: x86 and amd64, release and qemu, all built; helper,
  connection manager, miniports, PFW and mark outputs also built. Main
  xHCI warning-line counts: x86 release 270, x86 qemu 272, amd64 release 0,
  amd64 qemu 12. Both mark self-tests passed 239 checks each.
- build-ehci.ps1: release and qemu passed with 0 warning lines each.
- check-imports.ps1: release 13 binaries and qemu 13 binaries within their
  existing lists; the import lists were not changed.
- check-settings.ps1: failed on the two pre-existing stale exemptions,
  RdcUsbUasFastReset and RdcUsbUasNoAtaPassThrough. They were not changed.
- check-irql.py: 34 files, 1184 functions, 0 missing tags, 0 missing lock
  statements and 0 gaps.
- gather-fragments.py check: one refusal, question 1920 appears in both
  fragments/memedata3/docs/roadmap.md and fragments/mscuas/docs/roadmap.md.
  This existing dev conflict was left as recorded.
- Arrival hashes: 15 effective manifests, 308 rows, 0 stale hashes.
- check-text.ps1: ASCII and CRLF passed. The final count includes this
  integration record and is in the execution log.

No guest or hardware reading was made. Neither merge was committed or
aborted. The conflict markers are gone from the working files, but Git
could not create either worktree's index.lock, so the index still holds
its original unmerged entries. Both Windows pin files retain their branch
side, for the lane to repin.
