# An EHCI whose companions another driver serves

What was run for design record 0040, section 5 (roadmap task 3.28; question 154, option (a)), on branch `wt/ehcimode`, from `dev` at `20c39e0`. The change states the mode in `src/ehci/hcehci.c`'s head comment and `src/common/README.md` and holds it in a host test, `tests/host/test_ehci_mode.c`; no code changed. Host tests are model readings on the build host. No harness configuration and no guest were run.

The mode: `HCSPARAMS` N_CC above 0 and no companion controller in `UsbHcs`; the core hands a low speed device to the companions before the reset and a full speed one after it by `PORT_OWNER` (EHCI 1.0, section 4.2.2), passes over a port that reads `PS_OTHER_OWNER`, waits for no companion, makes no configuration access beyond the EHCI's own function, and its stop writes `CONFIGFLAG` 0 (record 0040, section 2). The one exception to the configuration rule is at the start, on an AMD 1002:4396 whose host does not answer `RdcUsbAmdSmbusRev`: `EhciSmbusRev` then scans the other functions for the SMBus function (record 0040, section 3). The test reads both that case and the host's answer (no scan).

A review of the first version found two faults, both fixed: the configuration claim was too wide (the exception above), and the port model kept a port companion-owned through the start, though `CONFIGFLAG` 0 to 1 clears every Port Owner bit (EHCI 1.0, section 4.2.1). The model now makes that transition, a port left owned by a firmware is routed back by the start, and all three ports are handed over by the poll and then passed over.

One reading of the specification differs from the record's wording. Section 4.2.2 says that once `PORT_OWNER` is set the EHCI's port register shows no connection (the connection state is removed from the EHCI port, a connect change is set) and that ownership returns to the EHCI when the device disconnects. The test's port model does that, so a port the companion owns reads `PS_OTHER_OWNER` alone and the core's `PS_CONNECT` flag beside it, kept for a controller that does show a connection, is not exercised. The test adds the return of the port after the device leaves, which the record's text asked to be checked against the specification.

## The checks

| What | Result |
|---|---|
| `scripts/test-usb.ps1`, MSVC 6.0 and Open Watcom 2 | the 28 host tests with each, 56 runs, every one exit 0 with 0 build warnings; `test_ehci_mode` 0 failures with each; no other test changed |
| `arrival.py check`, the three plans (`src-usbnt.json`, `candidate-usbnt.json`, `harness-usbnt.json`) | 7 files, 51,913 code tokens, 203 permitted regions, 0 differences; the other two, 0 differences each: the head comment is a comment, so `permitted-src.json` needs no entry |
| `ranges.py check` | 0 failures |
| The rule check | 19 files under `src/`, no fault |
| The text check | 482 files, ASCII with CRLF endings |

## The host test against altered copies

Each altered copy changed one place in a copy of the tree outside the repository and was built and run with MSVC 6.0; the tree was never altered.

| Altered | Failures | Where |
|---|---|---|
| `HasCompanions` always FALSE | 8 | no port handed over, no `PORT_OWNER`, no hand-off order, not reported as another's |
| `PORT_OWNER` not set by `ReleasePort` | 8 | nothing handed over, the second poll writes again |
| the low speed test left out (reset first) | 5 | port 1 reset before it is handed over |
| the full speed reset not written | 3 | ports 2 and 3's events lack the reset |
| `EhciPortStatus` ignoring `PORT_OWNER` | 6 | no port reported `PS_OTHER_OWNER`, the second poll writes |
| a configuration read of another function at the start | 4 | outside the EHCI's own function, at the poll's end, the stop and the release, and the answered SB700 case |
| a configuration read of another function at the stop | 4 | the same checks |
| the host's answer to `RdcUsbAmdSmbusRev` never taken | 1 | the answered 1002:4396 case reads other functions |
| the stop writing no `CONFIGFLAG` | 2 | `CONFIGFLAG` not 0 after the halt |
| the stop writing `CONFIGFLAG` 1 | 1 | `CONFIGFLAG` not 0 |

Not altered: the order of the stop's `CONFIGFLAG` write against the halt (the test reads that Run/Stop was clear at the write, but no altered copy of that was made), and `UsbPortPoll`'s own pass over `PS_OTHER_OWNER` (a port the companion owns shows no connection in the model, so the poll's other test, `PS_CONNECT` clear, passes it over first).

The test's port model now also keeps a port left owned by a firmware (port 3) and checks the start routes it back, with no port register written.

## Not read

A host that serves the companions with another driver: rdc-usb-windows' first image read it on Windows ME; no reading of the mode on a guest is part of this change.
