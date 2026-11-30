# The snapshot, counters and port lines of every core (design record 0072)

Host-only; not read in a guest. The image and the export's new sections are read by rdc-usb-windows's USB Tree once its door is built and `rdcuehci.sys` is repinned to contract 0.24, and the port lines once that driver runs this core; no guest reading is made here.

**What was built.** Branch `wt/coresnap`. The GCC readings below are of the branch at `189c4f00` and its last test change (an unused variable of `test_uhci_ct.c` removed, `test_uhci_ct` read again with GCC); the whole build at `189c4f00`.

## The host suites with GCC

WSL GCC 15.2, `-m32 -std=c89`, each suite's sources and defines as `scripts/test-usb.ps1` lists them:

| Suite | Checks | Failures | What it reads for record 0072 |
|---|---|---|---|
| `test_ctlcommon` | 1503 | 0 | the image's header and body with a model core: refusals below the header, the parts' places and counts before and after a start, a device and three pipes, every `max` from 48 to the whole image (the words that fit, flagged, nothing past them), the registers' rule (asleep, removed, retired, the core's own word), a parent pointer into no slot, deferred context, the lock let go; the counters at the start, the failed start, the stop and the clear; the identity's level words, the counters' and the ports' sections, both off at level 0; one change line and one count per root port change, none per poll |
| `test_ctdev` | 780 | 0 | the counters of a host's requests by their end, the pipes opened and closed, a presentation and an absence, a held request, an admitted reset |
| `test_uhci_ct` | 590 | 0 | USBCMD to SOFMOD and each PORTSC at their places, the schedule's heads, one change seen at the attach and none for the empty port, the table's members, after the release no register read and every schedule word none |
| `test_ohci_ct` | 304 | 0 | the 20 operational registers in order, each HcRhPortStatus, the HCCA's two words (told apart) and the list heads, a buffer below the header refused, the table's members, after the release as UHCI's |
| `test_ehci_ct` | 1081 | 0 | the capability and operational registers, each PORTSC, the frame list, the asynchronous head and the tree's root, empty powered ports making no change, no register read while `Asleep`, the table's members, after the release as UHCI's |
| `test_logx_ct` | 834200 | 0 | a notes cursor naming a core with a clear and no notes refused, the xHCI model's accepted |
| `test_front`, `test_ohci_ctm`, `test_logx`, `test_twohc`, `test_kept`, `test_stopdrain`, `test_sleep` | 121, 228, 54854, all, 84, all, all | 0 | unchanged behaviour (read at `c3848de9`) |

The xHCI suites are not built with GCC here (their headers are MSVC's and Open Watcom's); they are read in the whole build.

## Altered copies

29 altered copies of the change, each a copy of `src/` and `tests/` with one change, built and run with GCC with the suite it aims at. 28 fail their suite, as they must:

- the snapshot's writer letting a word cross `max`; the cut flag dropped; `NEEDED_BYTES` the bytes written; the registers read while asleep, and while removed;
- each counter's site removed or miscounted: accepted, a short end counted as success, a close, a held request, a reset, the stop, a failed start counted as a start, a clear;
- the change line made on every poll; the speed kept for an empty port (EHCI); level 0 served; the level word `FFFFFFFFh`; the ports' poll word the attempts';
- the cursor rule back on a table's `LogClear`; a parent found by following its pointer;
- UHCI's FRBASEADD read at SOFMOD and its PORTSC one place out; UHCI's schedule reader on the raw state, which the release outlives (`test_uhci_ct` after the release); OHCI's `HcInterruptDisable` kept; OHCI's HCCA words swapped; EHCI read while `Asleep`; EHCI's capability word 0 read at 4; UHCI's table without `LogClear`.

One passes: the pipe's slot written as 0, since the suite's only device is in slot 0; not caught.

## The whole build

`scripts/build.ps1 -SkipSelfTests` with the mirrors and rdc-usb-windows's checkout named (`-Xhci98`, `-UsbntMirror`, `-Windows`, `-WinusbMirror`), MSVC 6.0, Open Watcom 2, the NT 4.0 DDK, the Windows 2000 DDK and WDK 7.1, at `189c4f00`: every step passes up to the last, the VxD waits' images, which stopped for the Windows 3.1 DDK not linked into `tools\`; that step run alone once linked: the three images made, no warning.

- The text, rule, lists and fragments checks: OK.
- `scripts/test-usb.ps1`: 168 programs with each of MSVC 6.0 and Open Watcom 2, each exit 0, "Host tests PASSED". Among them, with each compiler: `test_ctlcommon` 1503, `test_uhci_ct` 590, `test_ohci_ct` 304, `test_ehci_ct` 1081, `test_ctdev` 780 and `test_logx_ct` 834200 checks passed; `test_xhci_snap` 34604 checks and `test_xhci_logx` 69597 checks, 0 failures; `test_xhci_adapt` and `test_xhci_enumctl` 0 failures; xHCI98's `test_log` 4496 checks, 0 failures. One build warning came from this branch's code, Open Watcom's W202 for an unused variable at `tests/host/test_uhci_ct.c` 1697, removed after the run; no other warning names a file this branch changes.
- `build-usb.ps1`, the contract's compile checks (`tests/compile`), the identifier lengths, RDCUQUAL: OK.
- The arrival and range checks: 0 differences each; the arrival hash check: 240 rows, each SHA-256 its file's, with the lane's three manifest fragments gathered.

**The self-tests skipped.** `tests/test-checks.ps1` fails two of its 26 cases on this branch (at `bf52deb5`): the case of a lane's stale manifest row copies the tree without `fragments/`, so the shared manifests' rows of the files this branch changes read stale and the refresh finds six rows where the case expects one. The case holds for a tree whose fragments are gathered, as a batch's is before its build (`scripts/README.md`, "The shared lists' fragments"); the build here was run with `-SkipSelfTests`.

## objcompare against `dev`

`scripts/objcompare.py --base-rev 6064ddd1` at `189c4f00` (the tree as built, its last test change aside): 106 units, four kits (NT 4.0 DDK, Windows 2000 DDK, WDK 7.1, Open Watcom 2), 353 objects the same, 71 different. The same: every seam-build object of `src/common` and of the UHCI, OHCI, EHCI and interim xHCI cores, as section 9 of the record expects (this branch's changes there are of the contract build alone). Different, as the record's changes say:

- every object of `src/xhci` with the x86 kits (21 units each with the NT 4.0 DDK, the Windows 2000 DDK and Open Watcom 2): `XHCIHC_COUNTERS` grew by word 366 (section 8), so the members of `XHCI_CORE` after `Counters` move by 4 bytes, which the listed byte differences show (`74` and `78`, `3c` and `40`); `xhci_enumctl.obj` and `xhci_adapt.obj` also grow, by the counted refusals and by the notes and the snapshot's header; `xhci_log.obj` by the default rung;
- `usblogx.obj` with each kit, the contract build linked into the xHCI image (`build-usb.ps1`'s third link), by the cursor rule (section 4);
- with WDK 7.1 (amd64), eight objects: `usblogx`, `xhci_log`, `xhci_logx`, `xhci_snap`, `xhci_cfgctl`, `xhci_enumctl`, `xhci_adapt`, `xhci_adapt_off`.
