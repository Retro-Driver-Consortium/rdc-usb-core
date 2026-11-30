# Retry burst, record 0078 step 1 fixes

These host-only readings follow the committed step 2 pair. No guest or
physical controller was exercised. No controller body or source range
moves in this pair; no part entry or state row is removed.

The retryburst handle unit joins the adapter units excluded from the
first link. The full xHCI image link still includes it. The interim
HcdRetryStatusLocked provider is listed among permitted host names and
returns value 0, tries 0 and XHCI_RETRY_NEXT_NONE, with return 0. Two new
adapter assertions check this answer. Step 2 already removed HcdRetryStart
and its off provider, so there is no Start forwarding body to list or test.
The setup/default/off tests remain in test_xhci_retryburst.

The part documentation names the interim provider. Minor 26's comment and
the record explain that step 4 completes its resume entries at the same
minor before integration, as the lane decided; a note to question 1531
records that decision. The contract stays at 0.27. Extra blank lines were
removed and test_cmd.c's manifest now names its record 0078 adaptation.

| Check | Result |
|---|---|
| build-usb.ps1 | All four kits, nt4/w2k/wdk71/ow, pass; 110 one-line compile rows plus the image check; 0 failed compiles |
| First link, each kit | 162 unresolved, 104 host names, 0 outside the contract |
| Service-header link, each kit | 33 unresolved, 0 outside the contract |
| Full xHCI image link, each kit | 50 unresolved contract services, 0 host names, 0 outside the contract |
| Source ranges | 15 files, 421 ranges, 1815 edits, 0 failures; destinations 0 differences |
| Whole-file arrival | 107 files, 403156 tokens, 88 regions (81 adaptations), 0 differences; 50 range-built files delegated |
| Rules | 202 source files, part lists pass |
| Fragments | 23 fragments of 11 lists gather |
| Text | 777 files, 16 self-test cases, pass |
| test-usb.ps1 -Rebuild | Full run, MSVC 6.0 and Open Watcom 2, 140 legs each, 280 total, exit 0 |
| Adapter suite | 1519 checks per compiler, 0 failures |
| Retry suites per compiler | burst and QEMU 282 each, retry 592, retryctl 69, 0 failures |

The pair was committed by the lane. Steps 3 and 4 remain.

The first-link host-name accounting above is superseded by the step 2
fixes: retryburst now holds controller logic and retryentry holds only
the handle wrappers. See retry-burst-step2-fixes.md.
