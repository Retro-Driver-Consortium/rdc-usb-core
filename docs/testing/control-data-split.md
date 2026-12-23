# A control data stage in as many descriptors as it needs

The readings of design record 0055 (roadmap task 3.35) on branch `wt/ctlsplit`, the code as committed at `52eda9a`, with dev `db9d53b` merged. Host tests, compiles and QEMU readings on the build host; nothing was read on a real controller or device.

## Answer

| Reading | Result |
|---|---|
| `scripts/build.ps1` whole, at `52eda9a` | `BUILD PASSED` |
| `test_ehci_ctlsplit` and `test_ohci_ctlsplit`, and `test_zlp_uhci` with UHCI's 256 packets, MSVC 6.0 and Open Watcom 2 | pass; the cores before the change fail both of the first two (Open Watcom 2) |
| Altered copies of the committed code (Open Watcom 2) | each found, two of them by the program crashing |
| (A) Every harness configuration | 1,124 checks: 1,106 pass, 0 fail, 18 not read, as before this record |
| (B) Eight configurations of an altered copy with one packet a descriptor | 316 checks: 310 pass, 0 fail, 6 not read |
| (B) with the jump to STATUS left out of EHCI | 6 of the checks of `ehci` fail: no device enumerated |
| (B) with a short packet not ending the data on OHCI | not found: `ohci` 41 checks, 0 fail (below) |
| (C) Stages of up to 65,535 bytes in a QEMU altered for it, seven configurations on EHCI, OHCI, UHCI and the interim xHCI core | 2,784 checks: 2,784 pass, 0 fail |
| (C) with the cores before the change (`52eda9a`'s parent) | fails from the first length above one descriptor: `ctl-ehci` 152 of 166 checks, `ctl-ohci` 476 of 548 |
| (C) with the OHCI fault (B) did not find | found: 301 of 548 checks fail |

## The host tests

What each program covers is at its head and in record 0055, section 8. The altered copies, each built and run with the program named:

| Alteration | Program | Result |
|---|---|---|
| `hcehci.c`: four qTDs a control pipe | `test_ehci_ctlsplit` | 33,847 failures |
| `hcehci.c`: five | `test_ehci_ctlsplit` | 33,764 failures |
| `hcehci.c`: a qTD of 5001h less the offset | `test_ehci_ctlsplit` | 17,536 failures |
| `hcehci.c`: of 4000h | `test_ehci_ctlsplit` | 50,067 failures |
| `hcehci.c`: no cut at whole packets | `test_ehci_ctlsplit` | 15,694 failures |
| `hcehci.c`: the toggle never flipped | `test_ehci_ctlsplit` | 185 failures |
| `hcehci.c`: flipped at each qTD | `test_ehci_ctlsplit` | 323 failures |
| `hcehci.c`: flipped after an even number of packets | `test_ehci_ctlsplit` | 428 failures |
| `hcehci.c`: the alternate next on the first data qTD only | `test_ehci_ctlsplit` | 39 failures |
| `hcehci.c`: on the last only | `test_ehci_ctlsplit` | 67 failures |
| `hcehci.c`: one data qTD fewer counted | `test_ehci_ctlsplit` | 1,191 failures |
| `hcehci.c`: no jump to STATUS after a short packet | `test_ehci_ctlsplit` | 36 failures |
| `hcehci.c`: a jump past STATUS | `test_ehci_ctlsplit` | 112 failures |
| `hcehci.c`: Actual of the first data qTD | `test_ehci_ctlsplit` | 480 failures |
| `hcehci.c`: the qTDs passed over left Active | `test_ehci_ctlsplit` | 24 failures |
| `hcehci.c`: no refusal of a stage too long | `test_ehci_ctlsplit` | the program crashes (it writes past the qTDs) |
| `hcehci.c`: the refusal one qTD late | `test_ehci_ctlsplit` | the program crashes (it writes past the qTDs) |
| `hcehci.c`: DATA0 first | `test_ehci_ctlsplit` | 1,201 failures |
| `hcohci.c`: a TD of 2001h less the offset | `test_ohci_ctlsplit` | 320 failures |
| `hcohci.c`: of 1000h | `test_ohci_ctlsplit` | 1,818 failures |
| `hcohci.c`: no cut at whole packets | `test_ohci_ctlsplit` | 512 failures |
| `hcohci.c`: the rounding from the room, not the selected length | `test_ohci_ctlsplit` | 625 failures |
| `hcohci.c`: DATA1 in every part | `test_ohci_ctlsplit` | 724 failures |
| `hcohci.c`: STATUS never marked queued | `test_ohci_ctlsplit` | 3,119 failures |
| `hcohci.c`: marked with the SETUP | `test_ohci_ctlsplit` | 1,820 failures |
| `hcohci.c`: a short packet not ending the data | `test_ohci_ctlsplit` | 134 failures |
| `hcohci.c`: Actual of the last part | `test_ohci_ctlsplit` | 1,472 failures |
| `hcohci.c`: a SETUP in each part | `test_ohci_ctlsplit` | 1,811 failures |
| `hcohci.c`: no buffer rounding | `test_ohci_ctlsplit` | 2,988 failures |
| `hcohci.c`: the continuation as before | `test_ohci_ctlsplit` | 150 failures |
| `hcohci.c`: a part queued while a cancel waits | `test_ohci_ctlsplit` | 28 failures |
| `usbxfer.c`: no refusal above 65,535 bytes | `test_ehci_ctlsplit` | 4 failures |
| `usbxfer.c`: no refusal of a page list | `test_ehci_ctlsplit` | 3 failures |

## The harness

GCC 15.2.0 in WSL; QEMU 11.1.0 (commit e470268ff4), `qemu-system-i386` for Windows, TCG, one QEMU of the run at a time.

```
python tests/harness/run_harness.py --cc "wsl -e gcc" --ld "wsl -e ld" --objcopy "wsl -e objcopy" --qemu <qemu-system-i386> --work <folder> --vm <folder>
```

**(A)** The whole run, the code as committed. Every stage there is one qTD or one TD.

**(B)** A copy of the tree in which `CtlPiece` gives one packet a qTD and `EHCI_CTL_TDS` is 40, and the part of OHCI is one packet; `--only ohci ohci-parts ohci-out-unlimited ehci ehci-ohci ehci-uhci ehci-irq ohci-irq`. Enumeration's string requests ask for 255 bytes of shorter strings, so a short packet comes before the last descriptor; the control OUT of 2,048 bytes to `usb-net` goes in 32 descriptors. On EHCI the planted fault shows that a short packet before the last qTD is met. On OHCI it was not found: the transfer still ended with the same length, because QEMU's device answers the further INs with nothing until the parts run out (traced in (C) below), so this reading does not show the STATUS part after a short packet; `test_ohci_ctlsplit` does. A control OUT of several qTDs on EHCI is read by the host test alone: no device on the EHCI of these configurations takes one.

**(C)** The seven configurations `ctl-` of the harness (`tests/harness/README.md`), the code of `src/` as committed at `1fd0408` (unchanged since `52eda9a`), in a QEMU altered for the reading and named by `--ctl-qemu`. The whole run on the unaltered QEMU above with the same harness is 1,124 checks: 1,106 pass, 0 fail, 18 not read, as before, the `ctl-` configurations left out.

| Configuration | Checks | Failed |
|---|---|---|
| `ctl-ehci`: `usb-ehci`, the device at high speed | 166 | 0 |
| `ctl-ohci`: `pci-ohci`, no OUT budget, full speed with 64-byte and with 8-byte packets | 548 | 0 |
| `ctl-ohci-parts`: the same, OUT budget 32 | 548 | 0 |
| `ctl-uhci`: `piix3-usb-uhci`, the two devices; whole stages to 256 packets (16,384 and 2,048 bytes), one byte more and 65,535 bytes refused `USB_ERR_PARAM`, the pipe good after each | 269 | 0 |
| `ctl-xhci`: `qemu-xhci`, the interim core, high speed and full speed | 523 | 0 |
| `ctl-ehci-irq`: the first with interrupts delivered | 174 | 0 |
| `ctl-ohci-irq`: the second with interrupts delivered | 556 | 0 |

Each is one run of the committed runner; an earlier run, whose runner took the device's counts as totals and ran the cases in another order, had the same figures. Run again once each with dev `46435a5` merged and the length of an xHCI stall, 0, asserted (it was recorded and not judged before): the same 2,784 checks, 0 fail. What is read on each device (UHCI's 65,535 is its 256 packets): whole stages IN and OUT of 65,535 bytes at offsets 0, 1, 40h, FC1h and FFFh of a page, of 1 byte to 32,768, and of the last length one descriptor holds and one more (EHCI 20,480 at 0, 20,479 at 1 and 16,385 at FFFh; OHCI 8,192, 8,191 and 4,097); 65,536 refused; on an IN, a short packet at 1 byte, a packet less one, a packet, 100 bytes, the middle, the last byte, and around each descriptor's end (there the device ends with a zero-length packet), at offsets 0, 1 and FFFh; a stall IN and OUT at 0, 100, a third, a half and the last byte, each pair followed by a whole transfer each way; several in turn, on two devices in turn where there are two. Judged: the status; `Actual` exact (of a stall, the qTDs before the halted one on EHCI, the packets before it on OHCI and UHCI); every byte; nothing written outside the stage; nothing after `Actual` of a good IN; the device's own count of OUTs with their bytes; no IN token after the data has ended; on EHCI the number of qTDs the device saw and the longest (65,535 bytes: four, IN and OUT). The stage's buffer starts on a 64 KB line, so from offset 2 on 65,535 bytes cross one.

**The altered QEMU.** From the tree of the maintainers' translator model (QEMU 11.1.2, commit `4cb9ba4e02e8cc6f5c7138c474d29ad5c129331c` of its local branch, the model left off), a separate copy, `i386-softmmu`, TCG; the patch is local, not tracked, SHA-256 `cca21e0e8307abbd858c35f9781d89951d114f3798ed35ca3f051f72abb925ee` (the program `1d0c07f9e97d2f9bbae6682ca804a2f18eb6f2a36dedd5e6b7a32a05b93f6f26`). It alters: `usb.h`, `data_buf` of 65,536 bytes; `core.c`, for the test device alone, a stall at a byte of a data stage, an IN token after a data stage has ended answered with a stall and counted (a setting answers it with nothing, as QEMU does), and the toggle a controller brings to each packet or qTD of endpoint 0 compared with the one the device expects (USB 2.0, 8.5.3, cited from knowledge), a difference counted and logged as a guest error; `hcd-ehci.c` and `hcd-ohci.c`, their toggle given to that comparison; `hcd-ohci.c`, an IN served a packet at a time as an OUT is (unaltered it takes a whole TD as one packet and turns the carry once), the first packet's toggle of a TD taken from the carry where the TD does not name it (unaltered it never reads the carry), and `ED_LINK_LIMIT`, 32, raised to 4,096, since 11.1's OHCI stops at more packets of one ED in a frame; `dev-ctlsplit.c`, the device `usb-ctlsplit` (properties `high`, `small`, `lenient`): vendor requests C1h (IN of the pattern, `wIndex` bytes of it), C2h (OUT, compared), C6h and C7h (the same, stalled at byte `wIndex`) and C3h (its counts). It follows the length-test device of rdc-usb-windows' `docs/testing/control-transfer-lengths.md`.

**Controls and planted faults**, the same QEMU and runner, copies of `src/`, one run each:

| Copy | Configuration | Failed |
|---|---|---|
| the parent of `52eda9a` | `ctl-ehci` | 152 of 166: the stages one qTD holds pass, 20,480 bytes at 0 the longest; 32,768 at FFFh is answered a stall, all but 128 bytes of the IN wrong; 20,481 at 0 makes QEMU's controller reset itself ("processing error"), the transfer ends at the harness's 10 s and the device is lost, so every later check fails with it |
| the parent of `52eda9a` | `ctl-ohci` | 476 of 548: 8,192 at 0, 8,191 at 1 and 4,097 at FFFh pass; one byte more of each fails (a stall, `Actual` the whole length, an IN's bytes wrong), as does every longer whole stage |
| the parent of `52eda9a` | `ctl-uhci` | 0 of 269: UHCI's refusal is older than the record |
| OHCI: a short packet not ending the data (the fault (B) did not find) | `ctl-ohci` | 301 of 548: every short case but those that end in the last part, each answered a stall |
| the same, the device told to answer an IN past the end with nothing (`lenient`) | `ctl-ohci` | 301 of 548, by the device's counts and the guest errors; the transfers themselves end good with the right `Actual` |
| EHCI: no jump to STATUS after a short packet | `ctl-ehci` | 42 of 166: each short case before the last qTD waits out 10 s |
| EHCI: the toggle never flipped | `ctl-ehci` | 39 of 166 |
| EHCI: no cut at whole packets | `ctl-ehci` | 88 of 166 |
| OHCI: DATA1 in every part | `ctl-ohci` | 169 of 548 |
| OHCI: a TD of 2001h less the offset | `ctl-ohci` | 178 of 548 |
| OHCI: STATUS never marked queued | `ctl-ohci` | no device enumerated |

**Why (B) did not find the OHCI fault.** The lenient row traces it: after the short packet the core goes on with the next part and the next, seven at 64 bytes a packet from offset 0, and QEMU's device answers each IN past the end with no data and no error (`do_token_in`, in its state after the data), so each part is short by all its bytes, the parts run out, STATUS is queued and the transfer ends good with the right length. The only marks are the IN tokens past the end and their toggles, which nothing in (B) counts. A device is not bound to answer so; one that stalls them, as this reading's does, fails the transfer. So (B) could not find it with QEMU's own devices, and (C) does.

**What (C) does not show.** It is an emulator's reading, and the device and the altered parts of the controllers were written for it. QEMU's EHCI gives the device a whole qTD as one token, so a packet's place in a qTD, and the packets a stalled qTD had moved, are not the bus's; its toggle is compared at each qTD's first packet only. QEMU's xHCI moves a control stage whole or not at all: a stall in the middle is a stall of the whole, `Actual` 0. UHCI's toggles are not compared. Full or low speed behind a transaction translator, a cancel in a data stage, and packets of 16 and 32 bytes are the host tests'. No fault of the cores was found.

## UHCI's control chain

The readings of design record 0055, section 11 (roadmap task 3.35-2) on branch `wt/core-uhcichain`. Host tests on the build host, and a guest reading in the harness (below); nothing was read on a real controller. The reading on Windows 98 SE is what task 3.35-2 still owes.

| Reading | Result |
|---|---|
| `test_uhci_ct`, MSVC 6.0 and Open Watcom 2, the suite alone | pass, 81,246 checks in each |
| `test_ctdev`, MSVC 6.0 and Open Watcom 2 | pass, 1,082 checks in each |
| The eight altered copies of section 11.3 in `tests/test-queue-uhci-mutations.py` | each rejected in both host builds, in its named case |
| `scripts/test-usb.ps1 -Rebuild`, every suite and altered-copy script, MSVC 6.0 and Open Watcom 2, at the code of `b5edc0b0` | exit 0 with each compiler; in each run every altered-copy script exited 0, 220 copies rejected: 186 of the six USB scripts, the eight new UHCI ones among them, and 34 of the heap script |

What the host tests read, by case of `test_uhci_ct`:

- **"UHCI control chain sized per transfer"**: the control pipe's 514 TDs; at 8, 16 and 64 bytes a packet, stages of 0, 1, 1,000, 2,049, 4,095 and 4,096 bytes, IN and OUT, polled and with the line, one chain of `packets + 2` TDs with nothing left to refill; each TD's PID, length and buffer address, the links depth first with STATUS terminating, the toggles alternating from DATA1, SPD on the data TDs of an IN alone, interrupt on completion on STATUS alone and only when the descriptors carry it; the TDs 32-byte blocks of the pool; the queue model runs the chain in one visit and the poll completes it once with its length, the queue head then idle.
- **"UHCI control chain short in the middle"** (packets 3 at 64 bytes, 300 and 512 at 8): the element held on the short TD, the poll moving it to STATUS, STATUS alone run, `Actual` the bytes moved. **"... stall in the middle"** (packets 64 and 400): `USB_ERR_STALL` with the bytes before the stall.
- **"UHCI client control at and above MaxControl"**: 4,096 bytes at an eight-byte default pipe through `RdcuXferSubmit`, one chain of 514 TDs, completed once with 4,096 bytes; 4,097 refused before queueing and logged ("exceeds 4096"): `RDCU_E_PARAM` from `RdcuXferSubmit`, `RDCU_CTL_NOT_SENT` with 0 bytes from `RdcuDevControl`.
- **"large configuration through UHCI's schedule"**: 2,048, 2,056 and 4,096 bytes with no batch, 4,104 with one, 65,535 with 15, a 2,453-byte reply to 65,535 with one; the CRC/timeout and STALL cases after the first refill at packet 514, 4,104 bytes counted. `MaxControl` 4,096 with an eight-byte default pipe; `test_ctdev`'s UHCI `MaxControl` without a packet term.

Compiled alone with MSVC 6.0 (`/c /O2`, `RDCU_ON_CONTRACT`) at `1703a411` and at `2f6bd381`, the objects of `hcuhci.c` and `rdcudev.c` had identical sets of undefined external symbols, 85 and 37.

**What the line cases do not show.** With the line they read the interrupt-on-completion bits the descriptors carry; the poll is run directly, so the interrupt's delivery is not read here.

### The guest reading

The configuration `uhci-chain-ct` of the harness (`tests/harness/README.md`, "UHCI's control chain") at the merge of the UHCI rig: the bare-metal test kernel on QEMU's `piix3-usb-uhci`, with the real `src/` of `0d9d07bc` (the rig changes `tests/harness` and documents alone), the harness at `a5aac4ca` and the test device at `854f92e7`. Each result line is held to its device and request, an IN's buffer filled with what is not its data, and each stall counted in its data stage. The first two rows were read again with the cancel's correction below, at `fd02c116`, with the same counts but for the configuration it corrects. It is a single emulator reading, one run of each configuration, with no operating system in the guest; nothing was read on a real controller. GCC 15.2.0 in WSL for the kernels, run with `--prebuilt`; TCG.

| Reading | Result |
|---|---|
| `uhci-chain-ct`, the QEMU with `usb-ctlsplit` below | 115 checks: 115 pass, at both |
| Every other configuration, QEMU 11.1.0 (`v11.1.0-12130-ge470268ff4`) unaltered, `qemu-system-i386`, SHA-256 `dbbf7242e5b0d295e54336c69034a266ee1cc117d7ac6e3060e38bb61651200b` | At `0d9d07bc`, 18 of 19 configurations with no failure and `ehci-uhci-irq-ct` stopped (13 of its 82 checks fail; below). At `fd02c116`, 19 configurations, 1,120 checks: 1,097 pass, 0 fail, 23 not read |
| Seven altered copies of `src/` in `uhci-chain-ct` | each fails, below |

What the 115 checks read, on three `usb-ctlsplit` (8-byte packets with a configuration of 4,104 bytes; 64 bytes with 2,600; 8 bytes with 65,535; the last two and `usb-net` behind a hub):

- **A configuration above 2,048 bytes.** The enumeration's own read had the whole length and the expected 32-bit FNV-1a hash of its bytes: 2,600 bytes in 41 packets, one chain; 4,104 bytes in 513 packets and 65,535 in 8,192, more than the 512 data packets of a chain, so through record 0089's refills. A client's read of 4,096 bytes (2,600 from the device with that configuration) had its length and hash too: 512 packets at 8 bytes a packet. Descriptors are compared by length and hash, not byte by byte.
- **The largest client stage.** Control IN and OUT of 2,049, 4,095 and 4,096 bytes completed with their lengths and every byte right, an IN's compared by the test kernel and an OUT's by the device; at 8 bytes a packet 4,096 bytes are the whole chain of 514 descriptors.
- **4,097 bytes refused.** On each device `RdcuXferSubmit` answered `RDCU_E_PARAM` for an IN, an OUT and a configuration read and `RdcuDevControl` answered `RDCU_CTL_NOT_SENT`, nothing moved, and the device counted no SETUP of them; an RNDIS message of 4,097 bytes to `usb-net` was refused at its submit. The core logged one line "exceeds 4096" for each of the 13 requests.
- **Short and stalled stages.** An IN of 4,096 answered with fewer bytes (at 8 bytes a packet 1, 1,001, 2,048 and 4,095; at 64 bytes 100, 2,048 and 4,095) ended with the exact length and one completed STATUS. The device counted one more IN token after the 2,048-byte data, the one its ending zero-length packet answers, and none after the others. A stall asked of the device at a byte of the first packet, a middle one or the last ended with `RDCU_E_STALL` and the bytes before that packet, and the device counted each stall in its data stage; a whole IN of 4,096 followed each stall and the short INs.
- **RNDIS.** Control OUTs of 2,048 and 4,096 bytes to `usb-net` went as one request each and were answered by their RequestID.

Altered copies of `src/`, one run each, the same harness and QEMU:

| Copy | Failed |
|---|---|
| `src/` of `1703a411`, before the chain (`MaxControl` of 256 packets) | 53 of 115: at 8-byte packets every client stage above 2,048 bytes refused, so its short and stalled cases and the device's counts of them with it; and the core's lines, which name 2,048 there. The 64-byte device passes |
| `MaxControl` without the core's largest transfer: no refusal | 8 of 115: on each `usb-ctlsplit` the three 4,097-byte requests through `RdcuXferSubmit` and the count of SETUPs, the RNDIS refusal, the core's lines; `RdcuDevControl` still refused, by its own scratch limit |
| no refill of a configuration read | 3 of 115: the configurations of 4,104 and 65,535 bytes, and the row of the core's error lines, one for each of the two |
| the refill starts one packet early | 2 of 115: the configurations of 4,104 and 65,535 bytes, the length right and the hash wrong |
| SPD left off an IN's data descriptors | 8 of 115: IN tokens counted after the short packet, in 8 of the 11 short stages |
| after a short packet the element moved to the next data descriptor in place of STATUS | 4 of 15: every device arrives without its product string, so no transfer case of `usb-ctlsplit` runs; the three RNDIS ones pass |
| a stall's `Actual` one byte too long | 11 of 115: every stall case |

**What the run found: a cancel left waiting with interrupts live.** At `0d9d07bc` `ehci-uhci-irq-ct` stopped at the unplug of a full-speed keyboard behind a UHCI companion, after the core's line "removed" and before the pipe's close returned: once in the run above, and once in 40 runs of that configuration alone. The cancel of the pipe's transfer (`HwPart`, `src/common/rdcudev.c`) reads the queue once it is off the schedule; a transfer the unplug had ended with an error meanwhile went on the done list there, nothing was left to abort, and no deferred run was asked for, so that with no other interrupt due the callback the close waits for was never made. The code is the shared layer's and the same for UHCI, OHCI and EHCI, and is in releases before this one. A host that polls each controller besides its interrupts makes the callback at its next poll. Corrected at `fd02c116`: the cancel asks for the run whenever the done list is not empty; `test_ctdev`, "cancel of a transfer the core finds ended", and its altered copy in `tests/test-queue-shared-mutations.py`, rejected in both host builds. With it, 200 runs of `ehci-uhci-irq-ct` alone, none stopped. That is an emulator's timing; the explanation is from the code and the logs of the two stopped runs, which show no more than where each stopped.

**The altered QEMU.** QEMU 11.1.2 (`4fc49f46`) with the local commits to `854f92e7` of branch `qm-ctlsplit` of the maintainers' QEMU tree, `x86_64-softmmu`, the program's SHA-256 `bed1d3b0636d4c944de4ad7b8e9ddbccbacae3708ca28e4d2bc74b66379e8f26`; not published. It is written again for this reading and is not the one of (C) above. It alters: `usb.h` and `core.c`, a control buffer of 65,536 bytes, taken above QEMU's 4,096 by the test device alone, a stall at a byte of a data stage, and counts of the IN tokens after an IN data stage has ended and of the STATUS stages; `dev-smartcard-reader.c` and `redirect.c`, kept at 4,096 bytes; `dev-ctlsplit.c`, the device `usb-ctlsplit` (properties `small`, 8-byte control packets, and `cfglen`, the configuration's length), whose head lists its requests. The UHCI model is QEMU's own, unaltered. Two build steps that do not reach the program were changed in the built copy: the script that links an install tree did nothing, and a failure to install the Python packages of QEMU's test tools, which the box had not got, did not stop the build.

**What the guest reading does not show.** QEMU's UHCI does not compare toggles, and it follows a chain without the bus time of a real frame, so neither the toggles nor the pace of a long chain is read here. The kernel polls: the interrupt on completion of a chain is not read. Packets of 16 and 32 bytes, low speed and a cancel in a data stage are not read here. Task 3.35-2's reading on Windows 98 SE is not made.
