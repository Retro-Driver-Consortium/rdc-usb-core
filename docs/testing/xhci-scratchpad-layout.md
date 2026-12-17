# xHCI scratchpad layout host tests

Record 0113 extends the controller allocation to the 10-bit scratchpad
count in HCSPARAMS2. The maximum controller block is 1061 pages
(4,345,856 bytes, 0x425000). It includes 36 fixed pages, two contiguous
array pages and 1023 scratchpad pages.

## Fixtures

- test_membuf checks every count from 0 through 64 against the original
  geometry. It checks hand-computed offsets and total sizes for 65,
  256, 257, 512, 513 and 1023, verifies alignment and non-overlap, and
  checks that 1024 returns XHCI_LAYOUT_TOO_MANY_SCRATCHPAD.
- test_xhci_adapt sends the 200- and 513-scratchpad HCSPARAMS2 values
  through RdcuCtlStart. It checks the 236-page grant for 200, the
  logged count, and an 8 KiB alignment request for 513 using a DMA
  address that would otherwise put the array across 64 KiB. A separate
  513-scratchpad case forces a 4 KiB-only grant that would place the
  array across the boundary. It checks for `RDCU_E_NOMEM`, a refusal
  log, release of the grant before start returns, and no controller
  initialization. A short capability window and an all-ones read
  still fail before allocation.
- test_xhci_fwhalt runs the real controller initialization with a
  modelled controller. It reads DCBAAP, DCBAA entry zero and each
  scratchpad array entry for 0, 64, 200, 513 and 1023. It checks both
  halves of each address against the expected carve.

## Before and after

The original before tree was copied to scratch with the new host
tests and the pre-0113 versions of xhci.h, xhci_mem.c and xhci_adapt.c.
Run from that tree, then from the changed worktree with a fresh output
path.

    .\scripts\test-usb.ps1 -Suite test_membuf,test_xhci_adapt,test_xhci_fwhalt -Rebuild -Out $out

The original before run exited 1. The final focused after run added
`test_xhci_zero64` to the suite list and included the misaligned grant
case below. It exited 0. MSVC 6.0 and Open Watcom 2 gave the same
results with zero build warnings.

| Suite | Before | After |
|---|---|---|
| test_membuf | 40180 checks, 9 failures | 53394 checks, 0 failures |
| test_xhci_adapt | 13 failures | All 2311 checks passed |
| test_xhci_fwhalt | 270 checks, 6 failures | 3909 checks, 0 failures |

The old layout returned status 4 where status 0 was expected for 65
through 1023 in the new cases. On the old adapter the "started" and
"adapter requests the full controller block" checks failed. In the
real init fixture, 200 scratchpads yielded
"scratchpads carved (got 0 / 0x0, want 200 / 0xC8)" and DCBAAP
remained zero.

## Misaligned grant regression

With the new 513-scratchpad case and the adapter's alignment check
absent, `test_xhci_adapt` exited 1 on both MSVC 6.0 and Open Watcom 2.
All four new assertions failed. The adapter accepted the block,
emitted no alignment refusal, held the grant at return and passed
it to controller initialization. With the alignment check present,
all four assertions passed as part of the 2311 checks above. Both
compilers reported zero build warnings before and after.

    .\scripts\test-usb.ps1 -Suite test_xhci_adapt -Rebuild -Out $out

## Other readings

    .\scripts\test-usb.ps1 -Rebuild -Out $out

All 162 suites passed on each of MSVC 6.0 and Open Watcom 2, with no
build warnings. The focused run above rechecked the adapter
diagnostics and scratchpad cases.

WSL GCC 15.2.0 ran the batch suite's 55 invocations, including the two
amd64-named entries, as 32-bit host programs. All 55 passed. This
follows the x86 GCC setup used for the split protocol range tests.
The test_pipe guard pages used mmap, mprotect and munmap.

On Windows, WDK 7.1 also built and ran test_packet and test_membuf
as amd64 programs with warnings treated as errors. They reported
237 and 53394 checks respectively, with zero failures.

    .\scripts\build-usb.ps1 -Kit w2k,wdk71,ow -Out $out

The Windows 2000, WDK 7.1 and Open Watcom image checks passed. The
xHCI image had 56 expected unresolved host-contract symbols and
zero outside the contract on each kit. The default invocation
exited 1 because the NT 4 DDK was unavailable.
