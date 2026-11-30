# The xHCI adapter and the host's mode 4 bar and loss (design record 0068)

Host-only: no guest shows it until rdc-usb-windows's `rdcuxhci.sys` links the adapter (its record 0060, step W3, whose cutover carries the guest reading).

## What was run

- `tests/host/test_xhci_adapt.c` built with GCC under WSL (`-m32 -std=gnu89`, `RDCU_ON_CONTRACT`, the suite's file list of `scripts/test-usb.ps1`), the adapter and its off unit included by the suite, the off unit's `HcdCtlMsg4Barred` and `HcdCtlMsg4Lost` taken under other names and answered by the suite: 0 failures, with every earlier case of the suite. The new checks: under a line, a deferred run while barred re-arms nothing and one after the bar is lifted re-arms again; a suspended controller whose host reports mode 4 lost is not resumed (the core's resume not made, the controller powered again), and the same controller with no loss is. The MSVC 6.0 and Open Watcom 2 runs of `scripts/test-usb.ps1` are the batch's whole build's, not run here.
- Three altered copies of `src/xhci/xhci_adapt.c` built into the same suite by `XHCI_ADAPT_SRC`, each failing it: the bar not read (2 failures), the bar read inverted (3), the resume's terminal given no loss (2).
- `scripts/arrival-usbnt/ranges.py check --map scripts/arrival/hcd-ranges.json` with xHCI98's repository as the source: 0 failures. `scripts/arrival/strip_compare.py --plan scripts/arrival/src-xhci98.json`: 107 files, 0 differences. `scripts/check-rules.py`: OK.

## Not run

No guest. The whole build's compilers.
