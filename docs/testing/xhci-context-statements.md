# The xHCI core headers' context statements (roadmap task 4.8)

Task 4.8, decided by the maintainers as "contract entries only": the context statements of the arrived xHCI98 headers (`scripts/arrival/src-xhci98.json`) are restated in the contract's terms for the functions the adapter (`src/xhci/xhci_adapt*.c`) calls, and for those alone. Each of the 49 functions in twelve headers is given a short comment naming its context and lock in the contract's vocabulary (`any`, `interrupt`, `deferred`, `work`; the controller lock held or not), taken from the adapter and records 0060, 0061, 0063 and 0065, placed directly on the function's declaration; every other function, and every constant, is left as it arrived. The change is comments only, so the arrival comparison (`strip_compare.py`, which compares C tokens with comments stripped) reads no difference.

| What | Result |
|---|---|
| The text check (Python port of `check-text.ps1`) | 747 files, ASCII with CRLF endings, 0 faults |
| The lists check (Python port of `check-lists.ps1`) | 85 ticked tasks, every summary sentence agrees |
| `scripts/check-rules.py` | 203 files under `src/`, no operating-system header or name; the one PENDING entry is `usbhsvc.h`'s `stdarg.h`, pre-existing |
| `scripts/gather-fragments.py check` | 0 fragments, each gathers |
| `gcc -fsyntax-only`, `-m32 -std=c89 -pedantic -Wall -Wextra -Werror`, `-D__stdcall=`, over a file including the changed headers that gcc can build (`xhci.h`, `xhci_bot.h`, `xhci_enum.h`, `xhci_log.h`, `xhci_pipe.h`, `xhci_poll.h`, `xhci_quirk.h`, `xhci_susp.h`, `xhci_tol.h`, `xhci_xstat.h`) | compile OK |
| `scripts/arrival/strip_compare.py`, plan `src-xhci98.json`, source a clone of [xHCI98 3.6.0.0](../legal-provenance.md#the-sources) | 107 files, 402191 code tokens, 0 differences |
| `scripts/arrival-usbnt/ranges.py check`, map `hcd-ranges.json`, same source | 0 failures |

`xhci_hw.h` and `xhci_stage.h` are not compiled by gcc: they include `xhci_usbport.h`, whose layout assertions gcc rejects (the batch's kit build compiles them); their edits are the same comment additions. `hcd_svc.h` is not changed: the adapter defines its names, it does not call them.

Not run by the lane: `scripts/check-text.ps1`, `scripts/check-lists.ps1` and `scripts/refresh-arrival-sha.ps1` (PowerShell, which the lane could not run); the first two are covered by the Python ports above. `scripts/refresh-arrival-sha.ps1 -Lane ctx48` was run on the branch afterwards: it wrote the twelve changed headers' `sha256_here` cells as rows of `fragments/ctx48/src/ARRIVAL-xhci98.tsv` (the shared manifest untouched), and its `-Check` then read 6 manifests with 1 fragment gathered, 240 rows, each SHA-256 its file's. No host test or guest was run: nothing runs these comments.
