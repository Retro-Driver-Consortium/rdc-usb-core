# Windows host-test build warnings

On the Windows build host, `scripts/test-usb.ps1 -Rebuild` exited 0 with
MSVC 6.0 and Open Watcom 2. Each compiler built and ran 159 suites with
zero build warnings. NASM assembled the VxD test switch with zero warnings.
This was a single forced rebuild of both compiler legs.

`scripts/test-usb.ps1 -WarningFixture -Compiler msvc6` exited 1 with
C4101. The same command with `-Compiler ow` exited 1 with W202. Each
reported one build warning. Neither fixture executable ran or received a
reuse stamp.

`scripts/build-rdcuqual.ps1` exited 0 with Open Watcom 2. All nine
Windows host suites passed, including `test_report`. The DOS program
linked. The host-test and DOS builds each produced zero warnings. This
was a single build and host reading.
