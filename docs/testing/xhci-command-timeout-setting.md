# The xHCI command timeout setting's host tests

What was run for design record 0033 (task 4.7): the command timeout a setting, default 5,000 ms, range 1,000 to 60,000 ms, the backstop computed from it. The code is `XhciCommandTimeoutSet`, `XhciCommandTimeoutMs` and `XhciCommandAgeMs` in `src/xhci/xhci_cmd.c`; the test is `test_timeout_setting` in `candidate/xhci98/test/test_cmd.c`. Build-host reading, run once (single). The build is of `dev` at `d170e23`, with this record the only change.

## What was run

`test_cmd.c` with `src/xhci/xhci_ring.c`, `xhci_xfer.c`, `xhci_tol.c`, `xhci_log.c`, `xhci_xpipe.c`, `xhci_caps.c`, `xhci_mem.c`, `xhci_port.c`, `xhci_quirk.c`, `xhci_stage.c` and `xhci_cmdtimer.c`, the source list of `candidate/xhci98/test/run-host-tests.cmd`, built with MSVC 6.0 (`cl` 12.00.8804, `/W3 /WX /Za /DXHCI_HOST_TEST`, include folders `src/include`, `src/common`, `src/xhci` and `candidate/xhci98`) and run on the build host. One suite of the runner, not the whole runner.

## Observed

`test_cmd: 1143 checks, 0 failures`, exit 0. The setting's case runs six values through the setter with a fresh state each time:

| Value given | Taken as given | Timeout used | Backstop |
|---|---|---|---|
| 1,000 | yes | 1,000 | 1,000 + 3 x 5,000 + 12,000 |
| 5,000 | yes | 5,000 | 5,000 + 3 x 5,000 + 12,000 |
| 60,000 | yes | 60,000 | 60,000 + 3 x 5,000 + 12,000 |
| 999 | no | 5,000 (default) | the default's |
| 60,001 | no | 5,000 (default) | the default's |
| 0 | no | 5,000 (default) | the default's |

Each also checks that the backstop is beyond the abort ladder's worst case and that the watchdog's first arm, at a command submit, is for the timeout used; before any setting the default reads 5,000 and the backstop 32,000. The suite's other cases (the abort's event orderings, the kept aborted TRB's lifetime, the restart after a rewrite) pass with it.

## Not read

The setter's alteration by a mutant was not tried here. The Windows host's setting `RdcUsbXhciCommandTimeoutMs` and its reading at a start are rdc-usb-windows's, as record 0033 says, and no guest was started. The other suites of `run-host-tests.cmd` were not run for this record.
