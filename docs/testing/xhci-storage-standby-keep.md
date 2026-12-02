# xHCI storage standby keep

Design record [0094](../design/0094-xhci-storage-standby-keep.md),
roadmap tasks 4.13 and 4.13-R. Windows build-host readings for the
implementation that carries this record.

## Before the change

With the first new cases against f72ccf73, both MSVC 6.0 and Open
Watcom 2 reported one failure in the Bulk-Only default suite, eight
in the medium suite and one in the controller adapter suite, with
zero build warnings. The XP policy still returned 1, the medium
probe still accepted capacity alone, and a successful Restore
State did not schedule a keep pass for the changed root port.

## Initial host readings

| Command or runner | Result |
|---|---|
| `scripts/test-usb.ps1 -Rebuild` | 159 suites passed on each of MSVC 6.0 and Open Watcom 2. Zero build warnings. |
| `tests/xhci98/run-host-tests.cmd` | 55 suites passed with the standalone runner, including two WDK 7.1 amd64 suites. Zero build warnings. |
| `rdcuqual/test/run-host-tests.cmd` | Nine suites passed with Open Watcom 2. Zero build warnings. |
| `scripts/test-nopopup.ps1` | All nine process cases passed on MSVC 6.0, Open Watcom 2 and WDK 7.1 amd64. |
| `scripts/test-testcache.ps1` | 49 cases passed. |
| Repository checks | Roadmap lists, ASCII and CRLF, source rules, suite coverage, version stamps and arrival fingerprints passed. The seven arrival manifests verified 288 rows. The three provenance script self-tests passed. |

The Bulk-Only transport model took a live sleep sample and compared
a separate wake sample. Matching blocks of 9, 512 and 4096 bytes
kept. The 4097-byte block, changed capacity, last byte of LBA 0,
serial, serial source and RMB, short probe data or a failed read, media
insertion or removal, and UNIT ATTENTION ASC 28h refused keep.
The two transports share the CRC vector `123456789` followed by
`00 00 00 09`, which produces `8A1D76C4h`. Both empty kept with
matching serial identity. Tests also covered reset attention,
stopped media, a retired VPD STALL with USB serial fallback, an
already recovered class data-phase STALL, cancellation, competing
admission, and scratch ownership after a capture timeout.

The controller adapter model observed that only the changed port
was marked after a successful restore. The register model confirmed
old-slot Disable Slot before quiet and DCBAA release, uninterrupted
pool ownership during replay, preservation of the presentation, and
a new resume epoch on only the changed port. An identity mismatch
withdrew the presentation and returned the port to normal enumeration.
An unconfirmed Disable Slot preserved the old slot and ring ownership.
A selectively suspended port refused keep with WHY_SUSPENDED.

## Follow-up on 0.1.2.0

On the build host, the focused cases run against rebased implementation
8cecebde failed on MSVC 6.0 and Open Watcom 2. A successful restore
armed the controller-wide keep flag for a local CSC pass. Recovery
invalidation left its device fence and pause behind. A retired USB
serial STALL marked a transport fault and prevented capture cleanup
after a restore without CSC. The oversized VPD 83h case, additional
NOT READY 04h qualifier and skipped-capture reason also failed.

With the fixes, the recovery case dropped the old device without replay
and cleared the pending wake. It released the local CSC pause while
leaving another owner's pause in place. The unchanged root port on a
successful restore released its capture fence and pause. With the
finish call omitted in a scratch copy, the latter assertion failed on
both compilers with zero build warnings.

The retired USB serial STALL refused the identity sample and released
the Bulk-Only capture pauses on the no-CSC path, leaving EP0 marked for
normal halt recovery. The oversized VPD 83h page fell back to USB
serial at capture and wake. An unexpectedly short VPD response still
refused the sample. NOT READY 04h/03h used the same stopped-drive
reason as 04h/02h, and a skipped capture in the next sleep cleared
that reason.

| Command or runner | Follow-up result |
|---|---|
| `scripts/test-usb.ps1 -Rebuild` | 159 suites passed on MSVC 6.0 and 159 on Open Watcom 2. Zero build warnings. |
| Focused adapter, enumeration, and Bulk-Only suites | Four suites passed on each compiler, including the QEMU-flavour Bulk-Only suite. Zero build warnings. |
| `tests/xhci98/run-host-tests.cmd` | 55 suites passed, including both required WDK 7.1 amd64 suites. Zero build warnings. The runner's outputs were redirected to scratch. |
| `scripts/test-nopopup.ps1` | Nine process cases passed on MSVC 6.0, Open Watcom 2 and WDK 7.1 amd64. Zero build warnings. |
| `scripts/test-testcache.ps1` | 54 cases passed. |
| `rdcuqual/test/run-host-tests.cmd` | Nine suites passed in a scratch copy with Open Watcom 2. Zero build warnings. |
| Repository checks | Roadmap lists, ASCII and CRLF, source rules, suite coverage, version stamps and arrival fingerprints passed. All 288 rows in seven manifests matched. The six record 0094 permitted adaptations matched their destination regions, and all three provenance self-tests passed. |

## Earlier fixture result and guest coverage

During the initial implementation, the separate Linux
`tests/host/tsyncrundown.py` fixture failed to compile its extracted
common code because its stand-in types lack
current declarations such as `USB_DEV` and `USB_PIPE.Dev`. The same
failure reproduced with both inputs taken from 676a8d00.

There are no driver-build or guest readings in this record. Windows
record 0128 owns the product integration. Task 4.13-R tracks the
guest grid and successful Restore State readings.
