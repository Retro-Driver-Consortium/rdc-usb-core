# Record 0082: the readers' pair Q1

Host-only readings for Q1, on the working trees based at core
`27ddb7da7b4482f722ec2cb8e46470887c4941dd` and the Windows base
used for [E1](0082-ehci-helpers-e1.md). These are working-tree
readings, not readings of committed changes. Nothing was run in a guest
or on a real controller. This record covers Q1 alone; Q2-Q4 remain.

## The move

`HcdQuirkStartRun` in `src/xhci/xhci_quirkctl.c` owns the revision read,
match, ordered notes (including the early identity mismatch), publication,
ASMedia write, stream dequeue decision, reset of QemuResyncOff and stream
counter mirror. Both Windows and the off host call this reader after
supplying raw found/value pairs through XhciQuirkSetValue. The early
identity is passed by value for this pair; Q2 moves that observation into
the attempt protocol. Windows keeps the raw reads, tolerance and firmware.

The moved suffix is pinned xHCI98 `src/hcd_quirk.c` lines 451-469 (19
lines), at commit `044021d0178de83f8c6b0818bc3aa1ecc10cc2f5`.
The map retains 423-450 as host-owned and adds the suffix through the
branch's fragment. Its four new edits supply the reader's opening,
replace the revision constant and identity arguments, and add the neutral
stream consumer and host milestone. The existing include and declaration
edits change in place. No whole-file arrival is claimed.

Contract 0.26 adds list (a)'s HcdCtlStartStreamHook in rdcuxhc.h, called
once after matching, consumption and the mirror, with no contract lock.
The off provider does nothing. Windows retains the QEMU stream hook and
re-mirrors its override. No new unit or build input is needed: quirkctl
and the off unit already build. The core link's host-name list includes
the new service. The door moves nothing.

The regenerated part lists contain 459 entries and 796 state rows.
List (b) loses HcdQuirkAsmFlow, XhciQuirkMatchAll and hcdQuirkNote, and
adds HcdQuirkStartRun. List (c) loses Hc.Quirk.Identity and
Hc.Quirk.PciRevision; it adds the existing host read Hc.IoSpaceLength,
which the fresh inventory finds. Other quirk/counter/door rows remain.
The list headers identify the working trees' base commits, since the
pair could not be committed here.

## Readings

| Check | Observed result |
|---|---|
| hcd-ranges check against the pinned source | 15 sources, 420 ranges, 1791 edits; 0 failures; all 44 destinations compared without differences |
| Source strip comparison | 107 files, 403156 code tokens, 88 regions (81 adaptations), 0 differences; 48 range-made files left to their range checks |
| Comparator self-tests | strip comparison 96 checks, 0 failures; ranges 0 failures |
| test-usb.ps1, MSVC 6.0 and Open Watcom | 138 legs each, 276 passed, 0 failed; this full run preceded the added listed-controller vectors below |
| Final focused rerun using the runner's unchanged compiler/link recipes | test_xhci_quirkctl: 499 checks per compiler; test_xhci_adapt: 1513 per compiler; all 4 legs passed |
| build-usb.ps1 | nt4, w2k, wdk71 and ow passed; whole-core links 163 unresolved, 105 host names, 0 outside contract; xHCI contract links 50 unresolved contract services, 0 outside contract; hsvc links 33 contract services, 0 outside contract |
| Rule check | 200 source files, 0 violations; part lists held to source |
| Part-list self-test | 0 failures |
| Fragments and text | 29 fragments across 9 shared lists gather; 783 text files, 0 faults |
| Four Windows surfaces against contract plus part entries | 51 driver and 67 core objects each; release 393 names, QEMU 484 names at each width; 0 unlisted |
| Windows state inventory and part check | 33 files, 6336 accesses (4876 reads, 1460 writes), 1401 distinct pairs, 0 outside the part |
| Windows source comparison | 160 files, 587168 code tokens, 1428 regions in 79 files, 143 line rules, 0 differences; 228 moved ranges |

The real reader suite covers forced, listed and unlisted stream decisions,
revision success and failed-read sentinel, diagnostic identity known,
unknown and equal, all quirk note positions, publication before the hook,
unlocked hook entry, reset of resync state, and a host override with its
counter re-mirrored. The adapter suite records the off host's handoff to
that reader with no cached identity. Its reader body is a recording fake;
the quirkctl suite includes the real body.

Six altered copies were compiled and run with MSVC 6.0: matching omitted,
matching after stream consumption, mirror omitted, hook omitted, mismatch
note omitted, and failed revision forced to zero. Every copy failed the
suite. These first altered-copy runs used the 373-check vectors before
the listed-controller expansion; no claim is made for another compiler.

Temporary-directory self-tests initially failed because restricted
permissions on automatically created directories prevented child creation,
even with TEMP/TMP at the designated scratch directory. The self-tests
were rerun with temporary directories inheriting their parent's permissions;
no repository check or test assertion was changed. State self-tests passed
139 access, 20 list, 6 part-list and 1 header case; surface and Windows
arrival self-tests also passed.

The Windows record with the same name holds its builds, imports, remaining
host suites and final checks. DOS, VxD, boot and function-driver builds
outside the two authorized worktrees were not run. Guest regressions stay
with the lane's final combined reading, as record 0082 requires.

## Commit handoff

Git refused creation of the core worktree's index lock. Q1 is therefore
left uncommitted, and Q2 has not begun. The intended pair's messages are
held by the lane. Windows core.commit currently identifies the core base
above; build-wdm warned about and built the changed core files. After
committing core Q1, the lane must replace that pin with the new core commit
before committing Windows Q1. No final committed pin is claimed here.
