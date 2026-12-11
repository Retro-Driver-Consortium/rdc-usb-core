# Record 0108 host tests - xHCI Bus Master Enable granted by the host

The Windows build host rebuilt `test_xhci_zero64` and `test_xhci_adapt`
with `scripts/test-usb.ps1 -Suite <suite> -Rebuild`. Both suites exited
0 on MSVC 6.0 and Open Watcom 2 with zero build warnings:
`test_xhci_zero64` 286 checks, `test_xhci_adapt` 2243 checks, on each
compiler. The tests use the suites' register model and fake host, not a
controller.

`test_xhci_zero64` runs the whole start (`XhciInitController`) on its
model with no stale high half. Granted and found clear: one Command
write, 0006h (Bus Master Enable set, Memory Space kept), after the HCRST
write and before the first ERSTBA write after it; the run step reached;
nothing owed after the read-back. Granted and found set: no Command
write. Not granted and found clear: refused at the gate, step 3, with
the Command value 0002h as the status, no register and no Command
written. Granted with a Command register that answers all ones: refused
at the gate with nothing written. Granted with a Command write that does
not take: refused at the restore step, step 17, the mark kept, no ERSTBA
written after the reset. The model never shows HCHalted at the run step,
so Run/Stop itself is not written there in any case; reaching the run
step is the evidence that the restore came first.

`test_xhci_adapt` reads, through `xadapt_life.c`'s fake of the
controller's initialization, the mark the start leaves: clear without
`RDCU_CAP_XHCI_RESTORE_BME` with a stale mark set before the start, set
on a restart with the bit, clear on the next restart without it.

`tests/compile/contract_host.c` asserts the minor 40 and the bit's value
apart from the four bits before it.

## Altered source copies

Each copy changes one file in place, is built and run with the suite
named, both compilers, zero build warnings, and the original put back.
Each test program exited non-zero on both compilers.

| Altered copy | File and change | Suite | Assertions that failed on both compilers |
|---|---|---|---|
| `late` | `xhci_init.c`: the restore step back after the event ring | `test_xhci_zero64` | `granted: bus mastering set before ERSTBA`, `stuck: no ERSTBA written after the reset` |
| `gateopen` | `xhci_init.c`: the gate accepts a clear bit without a mark | `test_xhci_zero64` | `no grant: refused at the gate`, `no grant: the Command read recorded`, `no grant: no register written` |
| `noreadback` | `xhci_init.c`: the restore step accepts a bit that reads back clear | `test_xhci_zero64` | `stuck: refused at the restore`, `stuck: the set still owed`, `stuck: no ERSTBA written after the reset` |
| `nogrant` | `xhci_adapt.c`: the start tests another bit than the grant | `test_xhci_adapt` | `grant: the mark at the initialization` |
| `grantearly` | `xhci_adapt.c`: the mark set before the start's reset of the extension | `test_xhci_adapt` | `grant: the mark at the initialization` |
| `grantalways` | `xhci_adapt.c`: the mark set whatever the bits | `test_xhci_adapt` | `no grant: no mark at the initialization, a stale one cleared`, `the grant was the one start's`, and five private routing cases of the unproved resume teardown |

In the `gateopen` copy the start without a grant went on to the run step
with Bus Master Enable clear, the state the gate exists to refuse.

## Whole build

`scripts/build.ps1` passed on the Windows build host: the text, rule,
lists, arrival hash and suite coverage checks, the per-unit compiles
and links, the contract compile-only checks, and 322 host test program
runs (161 suites on each of MSVC 6.0 and Open Watcom 2), each exiting 0
with zero build warnings. The altered copies above were run before two
later edits that changed comments only.
