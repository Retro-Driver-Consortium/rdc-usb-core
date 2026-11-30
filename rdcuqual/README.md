# rdcuqual

RDCUQUAL, a DOS program that checks a machine's USB host controllers (xHCI, EHCI, OHCI) before a driver is installed: it finds them on the PCI bus, reads their configuration and registers, and, when asked for an active run, takes a controller from the BIOS, resets it, runs a command and an interrupt through it, and resets its ports to find a device. It writes a report to the screen and, when asked, to a log, and ends with an exit code that a batch file can read. It is carried from xHCI98's XHCIQUAL (maintainers): the one part of this repository that is not independent of an operating system, which is why it sits outside `src/` (`AGENTS.md`, "The one exception, RDCUQUAL"). The folder's name is proposed (`docs/roadmap.md`, question 50).

`RDCUQUAL --help` prints its options and the order of runs it recommends. `hardware-testing.md` is the field guide: how to run it on a real machine, what each step reads and touches, how to read its report, and what to send back.

## Where it came from

The source is the xHCI98 3.6.0.0 snapshot, folder `xhciqual/`. `ARRIVAL.tsv` gives the source path, SHA-256 and Git blob ID and the same fingerprints for the working files. The design is record 0028. The README and `rdcu_version.h` were written here. `hardware-testing.md` adapts xHCI98's field guide.

The routing report (`route.c`) is built with xHCI98's Intel interrupt routing quirk as the driver is: `xhci_pirq.c`, `xhci_pirq.h` and the types header they include, `xhci_types.h`, are read from `../src/xhci/` (design record 0048, steps 3 and 4), where they are, and not copied (record 0028, section 3).

## Building it

With its own toolchain, Open Watcom 2 (`wcc386`, `wasm`, `wmake`, `wlink` with the DOS/32A extender as the program's stub), by its own `build.cmd`, which runs the batch-file guard (`test/check-bat-eol.ps1`), the nine host suites (`test/run-host-tests.cmd`, built for the build host with Open Watcom's NT target) and then the `makefile`. From the root of the repository:

```
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\build-rdcuqual.ps1
```

builds it in a copy under `out\rdcuqual-build` (the kit named by `WATCOM`), so that nothing is written into this folder; `scripts\build.ps1` runs it as one of its steps. The program is `out\rdcuqual-build\rdcuqual\rdcuqual.exe`, one file, with its linker map `rdcuqual.map` beside it.

## Checking it

`scripts/refresh-arrival-sha.ps1 -Check` checks the working-file fingerprints. No public upstream commit is pinned for the RDCUQUAL arrival (maintainers: "Snapshot + hashes everywhere").
