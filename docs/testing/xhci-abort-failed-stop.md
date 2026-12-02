# xHCI work-form abort failure

Design record [0095](../design/0095-xhci-abort-failed-stop.md).
Windows build-host readings for the implementation that carries this record.

The adapter suites call RdcuXferCancel through the real front on an xHCI
bulk pipe. An injected Stop Endpoint failure leaves a submitted transfer
outstanding until the test supplies a recovery drain. The checks require
RDCU_E_IO and zero wait ticks before the drain, and one callback afterward.
The empty pipe also returns RDCU_E_IO. Two consecutive injected failures
take two pause references and still leave one transfer for the drain.
The configuration queue suite checks the result of dispatch with a fake
RdcuXferCancel, including its exact USBD status on failure and on success.

The tests model the abort result and the drain on the build host. The
xHCI endpoint commands, recovery scheduling and Windows host pairing
have no guest reading in this record.

## Results

Ran `powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test-usb.ps1`
with `RDCU_REBUILD=1`. MSVC 6.0 and Open Watcom 2 each built and ran 159
suites. The command exited 0 with 318 passing runs and zero build warnings.
The focused suite summaries were the same on both compilers.

| Suite | Summary |
|---|---|
| test_xhci_adapt | all 1936 checks passed |
| test_xadapt_bot | 539 checks, 0 failures |
| test_xhci_cfgqueue | 574 checks, 0 failures |
| test_xhci_cfgqueue_host | 577 checks, 0 failures |

The contract compile checks passed all 22 legs. The text, lists, strict
lists lint, arrival fingerprints, source rules, suite coverage, version
stamps, kit fallback and identifier-length checks passed.
