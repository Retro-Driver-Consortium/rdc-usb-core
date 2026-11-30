# Tiers A and P of the connection manager: the arrival check and the build before any change

What was run for the arrival of tiers A and P of xHCI98's connection manager, with `cm/cm_query.h`, as the unadapted candidate in `candidate/xhci98/cm` and `candidate/xhci98/net` (roadmap question 95; task 5.1), on branch `wt/cm`: the arrival at `4b67b1a` (the files as the map brings them, comments as in the source), and the comments rewritten at `e2ee947`, with code tokens unchanged. Source: xHCI98 3.6.0.0, commit `044021d0178de83f8c6b0818bc3aa1ecc10cc2f5`, read through its git objects. Read on the build host; no controller, no emulator.

## The arrival check

| Check | Result |
|---|---|
| `strip_compare.py --plan scripts/arrival/candidate-xhci98.json`, the whole candidate, after the comments | 154 files, 836,223 code tokens and 260 script lines, 42 permitted regions (35 of them adaptations), 0 differences; 27 files made from ranges left to `ranges.py` |
| The same over the 33 files alone | 0 differences |
| `ranges.py check --map scripts/arrival/hcd-ranges.json` | 0 failures |
| `apply_renames.py --check-map` | exit 0; the four rows added (`XhciCmMode`, `XhciCmQueryName`, `XhciCmEjectConfirm`, the device text `xhcicm`) found in xHCI98's tree |
| Self-tests: `strip_compare.py` (85 checks), `apply_renames.py` (39), `find_citations.py` (42) | 0 failures each |
| `find_citations.py --map scripts/arrival/renames.json` over the 33 files | 1,125 citations in 695 comments as they arrived; 39 in 23 after the rewrite, the notices' rewording (maintainers: "Reword them") and the specification's date dropped from `tbt_regs.h` and `tbt_ring.c`, each one kept on purpose: the notices and the sentences that say where usb4-emu's code came from and on what terms, usb4-emu's documents cited as interface documentation (`ICM-PROTOCOL.md` and its captures), and Stor98's name |
| Each notice line `ARRIVAL.tsv` lists for `tbt_regs.h`, `tbt_ring.c`, `tbt_u4cm.c` and `tbt_u4cm.h` | present, as written, in the file |
| `scripts/check-text.ps1` | 436 files, ASCII with CRLF endings (16 self-test cases) |

## Each file compiled alone on the four toolchains

Each of the 33 files compiled alone, a header through a one-line unit that includes it, with the four kits of `docs/build-and-test.md` and `scripts/build-usb.ps1`'s flags for each (MSVC 6.0 with the NT 4.0 DDK and with the Windows 2000 DDK, x86, `/W3`; WDK 7.1's amd64 compiler, `/W3`; Open Watcom 2, `wcc386 -bt=nt -w3`), the include path `src/include` and the kit's own, each unit twice: as the driver builds it, and with `XHCI_HOST_TEST` (the host suites' build, which adds `tbt_u4cm.c`'s three test entries). `xhci_compat.h` brings no kit header (record 0031), so the kits' headers are not reached.

| Read at | Units | Compiles (4 kits x 2 builds) | Failed | Warnings |
|---|---|---|---|---|
| `4b67b1a`, before any change of comment | 33 | 264 | 0 | 0 |
| `e2ee947`, the comments rewritten | 33 | 264 | 0 | 0 |

A planted unit with a syntax error failed with Open Watcom 2, so a failure is seen. Compiled, not linked: the files call the connection manager's driver half through `TBT_HOST` and upcalls, which are not here.

## Not run

- Their host suites and the fake fabric (task 5.5): not here.
- `scripts/build.ps1` whole: the 33 files are outside `src/` and no step of it compiles `candidate/`; its arrival step is the check above.
