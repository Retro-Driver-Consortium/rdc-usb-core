# Retry burst, record 0078 step 2 fixes

Host-only readings; no guest or physical-controller reading.

No pinned source range moves in this pair. RdcuXhciRetrySetup and
RdcuXhciRetryStatusLocked move from xhci_retryburst.c into the new
xhci_retryentry.c adapter unit (16 lines including contexts). XhciRetryStart
and the status forwarding helper use core state. The first link now includes
the sweep and checks its host dependencies; the retry handle unit is excluded.
The host-name list includes hcdRetryInputsLocked and HcdRetryStatusLocked;
HcdRetryStart is absent. No legacy entry or state row is removed.
The contract remains 0.27; its list (a) paragraph names the temporary input
seam and the five injection seams. The record and question 1531's fragment
state when each temporary list (a)/(b) seam leaves.

The off input provider fills every byte. The adapter suite poisons the whole
input first and checks every byte. The burst suite now changes CCS across
sweeps, checks a completed stable-disconnect episode, its locked port note,
LastEpisodePort, return value and counter saturation. DIFFERENT and FAILED
revalidation both discard without a register read. Setup notes retain the
DWORD/other-type bits and the raw-value cap at 16383.

| Check | Result |
|---|---|
| build-usb.ps1, nt4/w2k/wdk71/ow | All four kits pass, 111 one-line compile rows plus image check, 0 failed compiles |
| First link, each kit | 164 unresolved, 106 host names, 0 outside the contract; no unused listed names |
| Service-header link, each kit | 33 unresolved, 0 outside the contract |
| Full xHCI image link, each kit | 50 unresolved contract services, 0 host names, 0 outside the contract |
| Source ranges | 15 files, 421 ranges, 1815 edits, 0 failures; every destination 0 differences |
| Whole-file arrival | 107 files, 403156 tokens, 88 regions (81 adaptations), 0 differences; 51 range-built files delegated |
| Rules | 203 files under src; part lists pass |
| Fragments | 23 fragments of 11 shared lists gather |
| Text | 779 files, ASCII and CRLF, 16 self-test cases |
| Selected host suites, rebuilt on MSVC 6.0 and Open Watcom 2 | 10 legs, 0 failures |
| Checks per compiler | retryburst 320, retryburst QEMU 320, retry 592, retryctl 69, adapter 1591 |

The selected suites use the definitions of test-usb.ps1 in a scratch copy
of its runner; no full-suite pass is claimed. Four new altered copies fail
on both compilers: missing Episodes increment (1 failure), always returning
0 (2), accepting refused revalidation (2), and dropping the DWORD note bit
(2). Each runs 320 checks.

Windows' four images were rebuilt against this core working tree; the
header/provider changes and handle-unit split are included. The build-time
pin named a4fb1a82; this was a build of changed sources, not that pinned
commit. The Windows record has the image and host-check counts. Earlier step 2 text claiming the lane's
commits did not exist was removed.

The surface and state self-tests still stop with access denied creating
subfolders under the requested scratch TEMP. Neither scan is claimed as
passing. Step 4 must regenerate the lists; host-unused retry-only entries
are named in retry-burst-step2.md. Steps 3 and 4 and the final guest readings
remain.
