# Host tests for the xHCI Bus Master Enable grant

The adapter tests use fake PCI configuration and the lifecycle fake. They
read the start note for clear and set Bus Master Enable, including the
complete Command value. An all-ones or short read produces no note. After
a granted start and suspend, the fake clears the bit as a PCI power
transition could. `testBmeResume` calls `RdcuCtlResume` and checks
that the grant reaches the fake `XhciResumeController` in
`tests/host/xadapt_life.c` for both Restore State and reinitialization.
The fake sets and reads back the bit, and the adapter keeps the start
running. A later start on the same handle without the grant makes no
Command write on resume.

The register model runs the real core. Its PCI and MMIO writes share one
sequence with the reset completion reads. The model records the HCRST
write, reads of HCRST and CNR clear, the single Command write, its
read-back, ERSTBA and the Run/Stop write. Both real core resume paths read
HCHalted before writing Command and read back Bus Master Enable before
ERSTBA and Run/Stop. The model supplies saved state for the Restore State
case and sets `BusMasterCleared` directly before both resumes. These
checks characterise the existing core behaviour.

## Before and after

The original BME comparison ran from the worktree with both Windows
compilers.

```powershell
scripts/test-usb.ps1 -Suite test_xhci_adapt,test_xhci_zero64 -Rebuild -Out <output-directory>
```

With the new tests and unchanged adapter, including its existing
scratchpad changes, both compilers built without warnings.
`test_xhci_adapt` exited 1 with seven failures. The new assertions reported:

```text
grant: clear BME note carries PCI Command 0402h
grant: set BME note carries PCI Command 0006h
grant: resume sets and reads back BME
grant: resume notes BME re-apply
```

The last three assertions failed in both granted resume cases.
`test_xhci_zero64` passed before the adapter change with 318 checks.

The final focused run included the scratchpad alignment check.

```powershell
scripts/test-usb.ps1 -Suite test_membuf,test_xhci_adapt,test_xhci_fwhalt,test_xhci_zero64 -Rebuild -Out <output-directory>
```

Both Windows compilers reported no build warnings and both BME suites
exited 0.

```text
test_xhci_adapt: all 2311 checks passed
test_xhci_zero64: 322 checks, 0 failures
```

In the earlier focused run, GCC under WSL passed both suites with
2304 adapter checks and 318 core checks. That build used
`-m32 -std=gnu89` and the sources, defines and include paths from the
Windows runner. GCC emitted file-scope array warnings for the offset
assertions.


## Other gates

The final `scripts/test-usb.ps1 -Rebuild` completed 324 program runs, 162 per
compiler, with exit 0 and zero build warnings. The text, lists and
source rule checks passed, and the arrival check matched 288 rows in
seven manifests.

The separate WSL run of `python3 tests/host/tsyncrundown.py` exited 1.
Its generated C did not compile against the unchanged shared transfer
code. GCC reported an unknown `USB_DEV` type and no `USB_PIPE.Dev`
member.

## Restore refused before the bit is set

`test_xhci_zero64` resumes with saved state on a controller whose CNR
stays set, on one whose doorbell offset changed, and on one that clears
CNR and HCHalted together. Each restore is refused with Command
unwritten. With CNR set the reinitialisation refuses too, at its reset,
and Command stays unwritten. In the other two it completes, and writes
Command once, after HCRST and CNR read clear.

With the core as it was before the restore checked readiness first, the
suite failed for the first two, on MSVC 6.0 and Open Watcom 2. With that
check but no second look at HCHalted, two of 359 checks failed for the
third. With both, each compiler passed 360 checks.

A further check holds the status word of the third refusal, the one that
the log reports, to the reading that refused. It failed, one of 361, while
the word kept the value of the earlier save, and passes now.

Two more refusals were added: a controller that is halted and ready but
still has HCRST set, and one that runs from the start. Every refusal by
the status registers now leaves its own status word. The refusal of
another controller logs its own line and leaves the status word as it was,
so the general line, where it is logged, shows that older value. For the two running
ones the suite sets Run/Stop and checks that the reinitialisation clears
it, and for the last also that it reads HCHalted before HCRST. With the core before this change four of 387
checks failed: the restore ran during the reset, and two refusals left
the earlier status. With it both compilers passed 388 checks.
