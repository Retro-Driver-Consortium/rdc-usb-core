# PCI Express hot plug done by the driver: steps 1 to 3

What was run for design record 0059, step 1 (roadmap task 5.8; questions 1201 to 1206), on branch `wt/tbtadapt` from `dev` at `27b2bc4`: `src/usb4/tbt_pcihp.c` and `tbt_pcihp.h` with `tests/host/test_pcihp.c`. Read on the build host; no controller, no emulator and no system: every reading is a host test's, on the configuration space the test models. Step 2, the contract's part, and step 3, the harness's configuration, are in their own sections below. No host of rdc-usb-windows or rdc-usb-dos calls either.

## The suite

`test_pcihp` over a modelled hierarchy whose configuration cycles route the way bridges route them, as `test_tbt_brnum.c`'s model does, with a watched Root Port and its slot (Presence Detect State, the attention button, a power controller and its indicator, Slot Control commands and Command Completed), links behind the Root Port and behind a dock's Downstream Ports that come up, or drop, at set times, functions that answer Configuration Request Retry Status a while, appear late, or change identity, BARs that size as hardware does, and writes that do not hold. A function behind a port answers only while every port above it has its link up. The model notes the first access below each port and every write to each function. Its head comment and its cases say what each covers; among them: a dock with two Downstream Ports, one empty; functions on the slot's own bus (an EHCI, a UHCI with its I/O BAR, an NVMe function); the power-on command and the 1.1 s guard where Link Active is not reported; the button's window, its cancel, the stop, an answer naming another generation, the power off, the indicator a second later, ejected and powered again only by the button or after the card is taken out; Command Completed never set; the six tries; a bridge that answers before its controller; a Downstream Port that does not report Link Active; a link that drops while it settles; endpoints with I/O Space, Bus Master or Memory Space set below a new chain; a chain numbered before with a BAR above 1 MiB (D1) beside a new function; kept chains whose windows or ranges do not hold together; a BAR that does not fit (D2); a BAR whose write does not hold; a function swapped between two looks; a branch whose guard first passes at the last try, and one whose guard passes at the third try with its controller not ready for two seconds more; a kept bridge that forwards; a new bridge's own BAR, placed and, where its write does not hold, left off; an endpoint that decodes on the slot's own bus; sixteen ports watched of seventeen granted, the last logged; the deadlines. And, added with what an independent review found: an endpoint with Bus Master set behind the third of three Downstream Ports, after the probes of every absent function; a Downstream Port whose Link Capabilities cannot be read; a new bridge whose BAR's sizing cannot put its value back (left off); a function replaced between a BAR's sizing and its write back (nothing written to the new one); a look again of a placed dock (a function come since behind a port whose window has room placed and told once, the watched port's guard first, the one told before never written; a port whose link came since, its controller not ready a while, its guard kept and the tries not run out, its controller behind a closed kept window untouched; functions on the slot's own bus not written again); Slot Control writes that fail and writes that do not hold (no state entered until one holds); a host that does not read the events (no look until it does, a kick kept, none lost). And, with what its second reading found: a function replaced inside `tbt_brnum.c`'s own sizing behind a bridge it numbers (nothing written to the new one); a look again that meets a bridge not numbered beside a function told (refused, nothing written to either, nothing taken away), and one of a dock whose windows have all closed (no window written); more functions than can be told (refused before anything is written); a new bridge whose sizing's write back fails once while the undo's holds, and one whose pause fails once (each left off all the same).

| Compiler | Checks | Failures |
|---|---|---|
| A host GCC, `-m32 -std=c89 -pedantic -Wall -Wextra -Wdeclaration-after-statement` | 325 | 0 |
| The same with the address and undefined-behaviour sanitizers | 325 | 0 |
| MSVC 6.0, Open Watcom 2 (`scripts/test-usb.ps1`) | not run | |

The runs with MSVC 6.0 and Open Watcom 2 are left to the batch build: `scripts/test-usb.ps1` finds those compilers only through environment variables on this branch. The GCC runs are not counted as the suite's readings of record.

The GCC command, from the repository's root:

```
gcc -m32 -std=c89 -pedantic -Wall -Wextra -Wdeclaration-after-statement -DXHCI_HOST_TEST -Isrc/usb4 -Isrc/include -Itests/xhci98 -Itests/host tests/host/test_pcihp.c src/usb4/tbt_pcihp.c src/usb4/tbt_brnum.c src/usb4/tbt_topo.c -o test_pcihp && ./test_pcihp
```

## The mutants

Each a copy of `tbt_pcihp.c` with one change, built with the suite by the host GCC; each must fail. 41 of 44 failed: the go callback ignoring a pending guard; `F_WAIT_EMPTY` never asked; `F_WAIT_EMPTY` asked at the last try too; no guard below the watched port; the guard below 0 ms after Link Active; the guard below 0 ms where Link Active is not reported; the watched port's own guard dropped; the tries not counted afresh past a guard; the last try completed past a guard it passes for the first time; a dropped link ignored; an endpoint with I/O Space or Bus Master not seen; the power off before the host's answers; the indicator off at once; an ejected card powered again on presence; Slot Control commands not one at a time; an answer naming another generation taken; a kept forwarding bridge's bus used; a new bridge's BARs sized with its Memory Space on; a bridge whose own transaction failed given its forwarding back; a BAR that holds an address not kept in use; a function whose transaction failed not written back; an endpoint that decodes not leaving its bus alone; a kept chain's windows not checked; a changed identity not told gone; an emptied slot not told gone; Interrupt Disable not set; a 64-bit BAR's upper half not written; every function marked the host's to start; sibling bus ranges not checked; the tries unbounded; absent functions tracked by the accessors; a Downstream Port whose Link Capabilities could not be read taken for no port; a new bridge's sizing not marked failed; the sizing's write back made without the identity read again; a look again past the watched port's guard; a Slot Control command not read back; looks while events wait; a write through the accessors with no identity read again; a look again through `tbt_brnum.c`; no room to tell counted; a new bridge whose pause failed not marked failed; a function told sized and written (the two checks that keep it so both taken out). Three did not fail, each because another check stands behind it: the sizing's write back without its own identity check (the accessors' write checks it again), a write to a function told let through by the accessors (no planner writes one), and a function told sized (the accessors refuse its writes); the two last taken out together failed. Six of the first thirty (the tries counted afresh, the last try past a new guard, the indicator's second, the commands one at a time, the unpaused sizing, the upper half) were not caught by the suite as first written, which gained the cases that catch them.

## The other checks

- `scripts/check-rules.py`: 181 files under `src/`, no operating-system header or name, no controller reaching into another.
- `scripts/arrival/strip_compare.py` with the plan of `src/` (`src-xhci98.json`, `tbt_pcihp.c` and `tbt_pcihp.h` among its files written new): 104 files, 0 differences.
- `scripts/check-text.ps1`: the text check.
- Not run: `scripts/build-usb.ps1`, which now takes `tbt_pcihp.c` as a unit on the four toolchains, and `scripts/test-usb.ps1`, which now runs `test_pcihp`; both are the batch build's.

## Step 2: the contract's part

`src/include/rdcutbt.h`'s hot plug part and `rdcuhost.h`'s `RdcuSvcPciWriteAt` at contract 0.12, `src/usb4/rdcupcihp.c` (questions 1207 and 1208), with `tests/host/test_pcihp_ct.c` over `test_pcihp.c`'s model, the services written in the test.

| Compiler | Checks | Failures |
|---|---|---|
| A host GCC, `-m32 -std=c89 -pedantic -Wall -Wextra -Wdeclaration-after-statement`, with the address and undefined-behaviour sanitizers | 93 | 0 |
| MSVC 6.0, Open Watcom 2 (`scripts/test-usb.ps1`) | not run | |

Not run: `tests/compile/build-contract.ps1`, whose `contract_host.c` now calls every entry of the part, defines `RdcuSvcPciWriteAt` and asserts the layouts; `scripts/build-usb.ps1` with `rdcupcihp.c` as a unit; both the batch build's.

**The work stack** (`RDCU_PCIHP_WORK_STACK_BYTES`, 8,192, provisional). A host GCC's frames on x86, each function's from `-fstack-usage`, summed down the deepest call path of `-fcallgraph-info`'s graph by a script of this reading's own, every call through a pointer taken to reach each accessor and the log, each recursion counted to its bound (seven levels): `RdcuPciHpWork` 2,816 bytes at `-O0` and 2,740 at `-O2`, its deepest path the window stage of `tbt_brnum.c` seven levels down to a guarded write that reads a port's capability and logs; `RdcuPciHpCreate` 720 and 692. The rest of the stated size is left for the host's services. MSVC 6.0's and Open Watcom 2's frames were not summed. The state allocated by the creation: 28,880 bytes on x86 (`sizeof`, the same GCC).

## Step 3: the harness

`tests/harness/pcihp.c` and `run_harness.py`'s `pcihp-xhci` and `pcihp-bridge` (question 1222). Its units compiled with the runner's flags by a host GCC (`-m32 -ffreestanding`), each name they leave undefined defined in the image.

One emulator reading so far, single, of `pcihp-xhci` as first written: `run_harness.py --only pcihp-xhci`, GCC and binutils in WSL, QEMU for Windows (its build of 11.1.0), TCG, the tree of `5e3038e`: the image built (21 units, no output); 23 checks, 15 failed. The handle was created over the root port (`pcihp: created 0 ports 1 refused 0`); after `device_add qemu-xhci` it placed nothing and logged nothing, and `device_del` left the function in its slot, so the second `device_add` was refused. Read in QEMU's source afterwards (not run again): on q35 the ICH9 LPC's ACPI hot plug of bridges is on by default and takes over a cold-plugged root port's hot plug (`hw/acpi/ich9.c`, `ich9_pm_reset_properties`; `hw/acpi/pcihp.c`, `acpi_pcihp_device_plug_cb`), so `device_add` turns the slot's power on with no native Presence Detect, Link Active or button event (`hw/pci/pcie.c`, `pcie_cap_slot_enable_power`, against `pcie_cap_slot_plug_cb`), and `device_del` waits for an ACPI eject. The handle stayed, as written, in its empty state with nothing present. The configuration now turns that ACPI hot plug off (`-global ICH9-LPC.acpi-pci-hotplug-with-bridge-support=off`), and each change of a port's state and each attempt is logged. Its reading is still to be made, with `pcihp-bridge`'s (`GUESTJOBS`, the final round).

## After the review of steps 1 to 3

Two faults an independent review of the three steps found in `tbt_pcihp.c`, fixed; host tests only, no emulator reading: `pcihp-xhci` and `pcihp-bridge` as configured have no way to make a Slot Status clear fail or to refuse a read of a function told, so neither fault can show in them (read in their configuration, not tried).

- A failed clear of Slot Status was ignored, so that the attention button's bit, still latched at the next look, was taken for a second press and cancelled the ejection the first began. The port now keeps the event bits whose clear failed (`TBT_PCIHP_PORT.Unacked`): one that reads set again is the same latch, its clear made again; one that reads clear is forgotten (record 0059, section 5.6). `test_pcihp`'s new case `testButtonClearFails`, over the model's Slot Status writes that fail (`FailSta`) and ones that take effect but answer failed (`StaLies`): a press whose clear fails twice leaves the window open, a press after the clear held cancels it, a press whose clear fails once lets the window run to the stop, and a press whose clear answered failed but took effect is forgotten, so that the next press cancels.
- A look again read the header, class, Command and BARs of every function before asking whether it was told, where `rdcutbt.h`'s ownership allows only the identity of a function told to be read; a host that enforced it failed the look before it found what had arrived. The walk now asks first, and of a function told reads only its identity, its class and its header's Multi-Function bit kept with what was told (`TBT_PCIHP_TOLD.Multi`; record 0059, "Step 1 as built"). `test_pcihp_ct`'s new case `testOwned`, on a host that refuses every read of a function told but its identity, and every write to it, from the PLACED event it read to the GONE: a look again of a multi-function xHCI told on the slot's own bus places its second function and a device come beside it, and the same behind a dock; nothing refused, the xHCI not written or told again.

| Compiler | `test_pcihp` checks | `test_pcihp_ct` checks | Failures |
|---|---|---|---|
| A host GCC in WSL, `-m32 -std=c89 -pedantic -Wall -Wextra -Wdeclaration-after-statement` | 341 | | 0 |
| The same with the address and undefined-behaviour sanitizers | 341 | 142 | 0 |
| MSVC 6.0 (`-nologo -W3`, the flags and include order of `scripts/test-usb.ps1`), by absolute path from the local kits | 341 | 142 | 0, no warning |
| Open Watcom 2 (`-zq -w3 -bt=nt`, the same) | 341 | 142 | 0; one warning, `one` defined and not referenced in `test_pcihp_ct`'s build of `test_pcihp.c`'s model, there before |

Nine altered copies of `tbt_pcihp.c`, each built with both suites by the host GCC, each failing: an event whose clear failed taken as new at the next look; a failed clear never remembered; a remembered clear kept after its bit reads clear; the walk reading a told function whole; a told function's Multi-Function bit taken as clear in the walk; not kept when told; not read before it is told; a told function left out of the walk's nodes (its BARs then not kept in use); and the file as it stood before the fixes.

`sizeof(TBT_PCIHP)` on x86 by a host GCC: 28,880 bytes before the fixes, 29,264 after (a word more in each port, told function and node).

## Task 4.7-R: empty PCI slots on the hosted HAL path

The NT 3.1 and NT 4.0 USB4-emu readings both show the tunnel coming up,
then the driver refusing port 2:1.0 with reason 1, numbering outcome 7
(access failure), and window outcome 0. The QEMU inventories before
attach show 2:1.0 forwarding buses 4 through 40, with bus 41 reserved
for its sibling. The refusal log identifies the stage.

The host suite `test_pcihp_ct` models a dock appearing in that range and
a HAL that returns two bytes of FFFFh for an empty ID read, so the
Windows host service fails the four-byte request. With the original
adapter on MSVC 6.0 x86, the model reported the same refusal and did
not place its xHCI (174 checks, two failures). With the adapter retrying
the vendor word after a failed identity dword, the model places the xHCI on
bus 6. A separate case fails the four-byte ID read of a present bridge
and verifies that the same access failure is still reported and no
bus number is written. MSVC 6.0 and Open Watcom 2 each ran 175 checks
with zero failures after the fix. Guest confirmation remains pending.

## The host's claim (contract 0.48)

`RdcuPciHpClaim`: `test_pcihp`'s `testButtonClaim`, a function not started and claimed or not, and a claim made while the port is stopping for another. Host tests only, with the `gcc` line above; no hardware, emulator or system. Three altered copies of `tbt_pcihp.c`, each failing: the window's end asking only the started functions; a claim taken and not kept; a claim made while stopping not asked at once. Not run: `tests/compile/build-contract.ps1` and `scripts/build-usb.ps1`, the batch build's.

## A refused stop (contract 0.50, record 0124)

Host suites alone, MSVC 6.0 and Open Watcom 2: `test_pcihp` 677 checks and `test_pcihp_ct` 229 checks, no failure. The old handle has no such entry, so the new cases do not build against it; instead thirty-three altered copies of `tbt_pcihp.c`, each built with MSVC 6.0, fail `test_pcihp` by its result, among them: a refusal taken as stopped, the first refusal deciding, the indicator left blinking, the generation not renewed, a function that left or could not be read not barring the power off, the bar kept past the card, a card changed between two looks unseen, a press taken before an owed look. The state allocated by the creation was not read again after the last fields. No guest or machine reading in this repository.
