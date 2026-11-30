# 0020 - WINUSB's three EHCI chip workarounds, split by kind

**Status: Agreed under the maintainers' decision on proposed records relied on by shipped code (roadmap, "Decided"). Roadmap question 34 records the maintainers' agreement to the three workarounds and their details.** It changes the behaviour of `src/common/usbdisc.c` by an edit of `scripts/arrival-usbnt/ranges.json` and of `src/ehci/hcehci.c` by regions of `scripts/arrival-usbnt/permitted-src.json`, each with its reason, as records 0010, 0012, 0014 and 0016 do; `candidate/usbnt` keeps WINUSB 1.4's text unchanged. No change to `src/include`: it uses the services the cores already call (`OsPciRead`, `OsPciWrite`, `OsGetConfig`, `UsbLog`). It brings code of WINUSB into `src/` for the first time; its rows are in `docs/legal-provenance.md`.

**Its number.** Records 0017, 0018 and 0019 are taken on the branch of other work not yet merged (`git log --all -- docs/design`); this record takes 0020, the next free number after them.

## Decided

- **Where WINUSB's EHCI chip workarounds live** (`docs/roadmap.md`, question 11; record 0003, EHCI question 2; maintainers: "Split by kind (Recommended)"), put to them as: "EHCI, all systems: WINUSB had three EHCI chip workarounds that arrive with the older systems' phases: AMD-8111 (its EHCI not used at all), ATI/AMD SB600/SB700 (a PCI config bit set), and VIA VT6212 (a PCI config bit set). Where should they live in rdc-usb-core?" The option read: the AMD-8111 rule (its EHCI not used) goes in discovery (`src/common`); the two configuration-bit fixes go in `src/ehci`, run at that controller's start (task 3.15).
- **They arrive with the older systems' phases, as separate, recorded changes** (record 0003, EHCI, "Decided"; maintainers: "With the older systems' phases"; task 3.5).
- **The questions of this record** (`docs/roadmap.md`, question 34): answered by the maintainers, each entered beside its question: the SB600/SB700 bit set wherever WINUSB or Linux would set it (maintainers: "Union of both (Recommended)"); the AMD-8111's EHCI left untouched (maintainers: "Leave it untouched (Recommended)"); the SMBus function found by the start's own scan (maintainers: "Start scans for it (Recommended)").

## What this record is

**What changes.**

- **Discovery** (`UsbInit`'s scan, `src/common/usbdisc.c`): an EHCI whose identity is AMD-8111's, vendor 1022h and device 7463h, is not taken. One line is logged; its OHCI companions are taken as before, with no EHCI linked to them, so they serve its ports.
- **The EHCI start** (`EhciStart`, `src/ehci/hcehci.c`): a new function, `EhciChipFixes`, called once at every start before the controller is touched. On ATI/AMD 1002:4386, and on 1002:4396 when the SMBus function 1002:4385 reads revision 3Bh, 3Ah or 10h-1Fh (question 1), it sets bit 3 of the configuration byte at 53h; on VIA 1106:3104 whose revision is 6xh, bit 5 of the byte at 4Bh. Each fix logs one line.

**What stays.** Every other controller is found, set up and started as before, with no configuration read or write added: the start's new function decides by the identity discovery already holds (`USB_HC.VendorId`, `USB_HC.DeviceId`) and reads configuration space only for those three identities. The interim seam (`usbnt.h`, `usbos.h`), the contract (`rdcuhost.h`), the other cores, the harness and `candidate/usbnt` are unchanged. No setting is added: WINUSB has none for these three, and none is asked for.

**What it does not decide.** WINUSB's global reset and BIOS hand-back (task 3.5, question 10); the Intel xHCI port routing that follows the workarounds in WINUSB's `usb.c` (lines 138-162), which is the xHCI's and not part of question 11; how a host that resumes a controller from a sleep state without a new start keeps the two bits (section 4.4).

Line numbers are those of `src/` at rdc-usb-core `d50c455` unless another source is named.

### What was read

- [WINUSB 1.2 snapshot](../legal-provenance.md#the-sources): `src/core/usb.c`, lines 92-136 (`usb_skip`, `find_pci`, `usb_quirks`) and 280-317 (`usb_start_all`), the lines record 0003 cites (99-100, 120-129, 130-134) read in full; `src/core/corent.c`, lines 292-310 and 380-402, the two calls of `usb_start_all` and the lists they pass; `MANUAL.md`, lines 682-684 and 916-917.
- Linux at commit `c6859eed755df351a3978b33cb92365f9b3e8f06` (torvalds/linux), the two files of it mirrored for xHCI98's own work and read in that mirror: `drivers/usb/host/pci-quirks.c` (`amd_chipset_sb_type_init`, `usb_amd_hang_symptom_quirk`) and `include/linux/pci_ids.h` (`PCI_VENDOR_ID_ATI`, `PCI_DEVICE_ID_ATI_SBX00_SMBUS`, `PCI_VENDOR_ID_AMD`, `PCI_VENDOR_ID_VIA`, `PCI_DEVICE_ID_VIA_8235_USB_2`). Read as interface documentation (`docs/legal-provenance.md`, "Facts from other open-source stacks"); nothing of them is copied.
- EHCI 1.0 (`ehci-r10.pdf`, Revision 1.0, the copy records 0012, 0016 and 0017 name): section 2.1, Table 2-2 (offsets 14h-5Fh: "Register implementation as needed for specific PCI device"); section 2.3.1, HCRESET ("PCI Configuration registers are not affected by this reset").
- rdc-usb-core at `d50c455`: `src/common/usbdisc.c` (`AddControllerAt`, `UsbInit`), `src/ehci/hcehci.c` (`EhciHandoff`, `EhciStart`), `tests/host/test_disc.c`, `tests/host/test_ehci_stop.c`.

**Not read, and so not claimed.** Linux's EHCI PCI glue, `drivers/usb/host/ehci-pci.c`, where Linux applies its own forms of these fixes: no mirror of it exists in any tree read here, so neither its conditions nor its stated meaning of the two bits were read. No datasheet of the AMD-8111, the SB600, the SB700 or the VT6212 was read, and no erratum of AMD's. What each bit does, and why the AMD-8111's EHCI is not used, are therefore WINUSB's comments alone (section 1); this record does not confirm them. No machine with one of these chips was available, and QEMU emulates none of them (section 6).

## 1. The three workarounds, as WINUSB has them

WINUSB 1.2, `src/core/usb.c`:

| Chip | Identity and condition | What WINUSB does | Its stated reason (its comment) | Lines |
|---|---|---|---|---|
| AMD-8111 | EHCI 1022:7463 | `usb_skip` returns 1: the controller is not used at all, not handed off from the BIOS, not started, and is counted as "another device" on its interrupt line (`irq_shared`, line 192) | "AMD-8111 EHCI does not work (AMD erratum); its OHCI companions handle the ports" | 99-100 |
| ATI/AMD SB600, SB700 A12 | EHCI 1002:4386; or EHCI 1002:4396 when the first function 1002:4385 in WINUSB's list reads revision (offset 08h) 3Bh; revision 0 when there is none | Reads the byte at 53h and writes it back with bit 3 (08h) set, always (also when already set); logs "usb: AMD SB600/SB700 EHCI fix applied" | "EHCI stops responding unless "disable async park" is set" | 120-129 (with `find_pci`, 104-110) |
| VIA VT6212 | EHCI 1106:3104 whose revision (offset 08h) is 60h-6Fh | Reads the byte at 4Bh and, when bit 5 (20h) is clear, writes it back with bit 5 set; nothing logged | "no async schedule park" | 130-134 |

All three apply only to a function of class 0C0320h that `usb_skip` does not pass over (line 119). `usb_quirks` runs first in `usb_start_all` (line 290), "applied before any controller is touched": before the BIOS hand-off of every controller and before any start.

**The list WINUSB searches for the SMBus function** is the list `usb_start_all` is given. At boot (`corent.c`, line 305) it is every function of WINUSB's PCI scan (`pcis`, filled by `pci_scan`). In the Plug and Play path of Windows 95, 98 and ME (`corent.c`, lines 380-400) it is `sub`, only the controllers the Configuration Manager gave it, so the SMBus function is not in it, its revision reads 0, and the SB700's 1002:4396 is not fixed there; the SB600's 1002:4386, which needs no SMBus, is. This record does not carry that difference (section 3.3).

**Where the bits lie.** Offsets 4Bh and 53h are in the range EHCI 1.0, Table 2-2, leaves to the device ("14-5Fh ... Register implementation as needed for specific PCI device"); the specification gives them no meaning.

## 2. What Linux has, read in `pci-quirks.c`

`amd_chipset_sb_type_init` identifies the southbridge by the SMBus function ATI 4385h (`PCI_DEVICE_ID_ATI_SBX00_SMBUS`) and its revision: 10h-1Fh SB600, 30h-3Fh SB700, 40h-4Fh SB800. `usb_amd_hang_symptom_quirk` is true for an SB600, and for an SB700 whose SMBus revision is 3Ah or 3Bh, with the comment "SB600 and old version of SB700 have hang symptom bug". Which EHCI identities Linux tests with it, and what it writes, are in `ehci-pci.c`, not read.

**The difference that can be seen from what was read.** WINUSB's condition for 1002:4396 is SMBus revision 3Bh only; Linux's predicate also takes 3Ah, and takes any SB600 revision. WINUSB fixes 1002:4386 whatever the SMBus says. Whether Linux fixes 1002:4386 on a machine its predicate rejects cannot be told without `ehci-pci.c`. The work took WINUSB's condition, as task 3.15 says ("each from WINUSB's code by its record"); question 1 asked whether to widen it, and the maintainers chose both conditions together (section 3.2).

**Linux's predicate, read again in full for question 1's answer** (the same mirror, `pci-quirks.c` lines 146-194, 209-226 and 302-313; the file's SHA-256 `490a44a2447031469c30f734380580fe45facf03d19a7c03e075434338c8de64`; `pci_ids.h`, SHA-256 `55928d1f2c4f7e6b912c54baf64b876fc8cd4d083d2016a45a87ca33ebc9439d`, lines 412 and 636). `usb_amd_hang_symptom_quirk` takes the generation and revision `amd_chipset_sb_type_init` records once: the first function 1002:4385 that Linux's `pci_get_device` returns; its revision 10h-1Fh is an SB600, 30h-3Fh an SB700, 40h-4Fh an SB800, any other an unknown generation. With no 1002:4385, it looks for AMD's SMBus functions 1022:780Bh (`PCI_DEVICE_ID_AMD_HUDSON2_SMBUS`: Hudson-2, Bolton or Yangtze by revision) and then 1022:145Ch (Taishan), generations the predicate never takes; with none of the three, not an AMD chipset. The predicate is true for an SB600, and for an SB700 whose revision is 3Ah or 3Bh. So it is true exactly when the first 1002:4385 found reads revision 10h-1Fh, 3Ah or 3Bh; the EHCI it is tested on is chosen in `ehci-pci.c`, still not read.

`pci_ids.h` names 1106:3104 `PCI_DEVICE_ID_VIA_8235_USB_2`; it has no constant for 1002:4386, 1002:4396 or 1022:7463 (searched for the numbers; not found).

## 3. The change

### 3.1 Discovery: the AMD-8111's EHCI

In `UsbInit`'s scan, where a function of class 0C03h with programming interface 20h passes `RdcUsbDisableControllers`, the scan compares the identity it has already read (offset 0, four bytes) with 74631022h. Equal: no `AddController`, so nothing more of the function is read, written or mapped, and one line is logged:

`bb:dd.f: AMD-8111 EHCI (1022:7463) not used, its ports left to its OHCI companions`

at `LOG_INFO`, the level of the line "found ..." that a controller taken logs. An EHCI that `RdcUsbDisableControllers` already leaves out logs nothing more. The companion linking that follows finds no EHCI in the device, so the OHCI companions keep `USB_HC.Ehci` NULL and serve every port they own, as on a machine with no EHCI. Nothing else in the scan changes: it reads the same registers in the same order for every other function.

**Adopted for the work, open to the maintainers:** the rule compares the whole identity (vendor and device, all 32 bits), as WINUSB does, and has no revision condition; the AMD-8111's EHCI is left untouched, as WINUSB leaves it: no BIOS hand-off, no reset, `CONFIGFLAG` not written (question 2 asks whether to touch it).

**Context.** `UsbInit`'s, unchanged: work context, no lock held.

### 3.2 The EHCI start: `EhciChipFixes`

A new static function in `src/ehci/hcehci.c`, placed before `EhciStart` and called by it once the capability registers have been read and found present (`HCSPARAMS` not all ones) and before the BIOS hand-off (`EhciHandoff`), so before anything is written to the controller, as WINUSB runs its fixes "before any controller is touched". It is called at every start, so a controller started again (a Plug and Play restart, a host's new `UsbInit`) is fixed again; both fixes are idempotent.

- **SB600, SB700.** `Hc->VendorId` 1002h and `Hc->DeviceId` 4386h, whatever the SMBus function says (WINUSB's); or 4396h with the SMBus function's revision (section 3.3) 3Bh (WINUSB's), or 10h-1Fh, 3Ah or 3Bh (Linux's predicate, section 2): the union the maintainers chose (question 1). Built: `1002:4386`, or `1002:4396` and the revision `r` with `10h <= r <= 1Fh`, `r = 3Ah` or `r = 3Bh`; a revision of 0 (no SMBus function found) is in neither. This condition is a fact read from Linux, written here fresh; no code of Linux's is in `hcehci.c` (section 5). The byte at 53h is read and written back with bit 3 set, written also when already set, as WINUSB writes it. Logged: `ehci: AMD SB600/SB700 fix, configuration 53h bit 3 set (was xx)`.
- **VT6212.** `Hc->VendorId` 1106h, `Hc->DeviceId` 3104h, and the revision byte at 08h, read only then, 60h-6Fh. The byte at 4Bh is read and, when bit 5 is clear, written back with it set, as WINUSB does. Logged: `ehci: VIA VT6212 fix, configuration 4Bh bit 5 set (was xx)`, or `... bit 5 already set` when nothing is written. WINUSB logs nothing here; the line is added so that a log says which fix ran (adopted for the work, open to the maintainers).
- **Any other controller:** nothing read, nothing written, nothing logged.

Accesses are one byte wide (`OsPciRead` and `OsPciWrite` with size 1), as WINUSB's (`pci_rd8`, `pci_wr8`) and as `EhciHandoff` already writes. The lines are at `LOG_INFO`, the level of the start's other lines.

**Why before the hand-off, and why HCRESET does not undo it.** EHCI 1.0, section 2.3.1: "PCI Configuration registers are not affected by this reset", so the bits set before the start's reset hold after it. Running first keeps WINUSB's order, in which the fixes precede the BIOS hand-off.

**Context.** `EhciStart`'s: work context, no lock held. It may sleep nowhere and takes no lock.

**A small, separate function.** The change to `hcehci.c` is the function (with its helper for the SMBus, section 3.3) in one block before `EhciStart`, and one line in `EhciStart`, two regions of `permitted-src.json`, apart from every line other work changes in that file.

### 3.3 The SMBus function, found by a scan of its own

WINUSB finds 1002:4385 in the list it was given (section 1). The core has no such list at the start: discovery keeps only the controllers it takes. So the start, for a 1002:4396 only, scans configuration space itself, as `UsbInit` does: buses 0 to `RdcUsbMaxPciBus` (the same setting and default as discovery), devices 0-31, functions 0-7; a device whose function 0 reads all ones or zero ends there; a function the host keeps from the core (`OS_PCI_ID_HIDDEN`, record 0014) is passed over, and its device's other functions are visited by the header type of function 0; functions 1 to 7 only of a multi-function device. It stops at the first function whose identity is 43851002h and reads its revision byte (offset 08h); none found, the revision is 0, as WINUSB's. **Adopted for the work, open to the maintainers.**

What it costs: nothing on any machine but one with an EHCI 1002:4396, where the SMBus function, on the same southbridge, is found within bus 0 in a few dozen reads; the whole scan, 8,192 identity reads at the default setting with bus 0 alone answering, only on a 1002:4396 with no SMBus function found.

What it changes from WINUSB: the SB700's fix is applied on every host, including a host where the controllers come one by one from a Plug and Play manager, where WINUSB's list lacks the SMBus function and does not apply it (section 1). The core has one path for both, and the condition is the chip's, not the host's.

### 3.4 What stays as it is, and why

- **`AddControllerAt`** is unchanged: the AMD-8111's rule is in the scan, before it, so a Plug and Play replacement through `AddControllerAt` (which has no caller in `src/` today) is not covered. A host that hands the core a controller by its own path, when one exists, applies the rule there (section 4).
- **`EhciStart`'s other steps** (the hand-off, the halt, the reset and what follows) are untouched.
- **No setting** turns a fix off. WINUSB has none; a user of a machine with one of these chips who needs the EHCI left alone has `RdcUsbDisableControllers` already.

## 4. What each host sees

The hosts that run the UHCI, OHCI and EHCI cores call `UsbInit` and need no change: rdc-usb-windows's NT 3.1 to 4.0 driver (`src/nt/ntmain.c`) and its Windows 95 VxD (`src/vxd/rdcuvxd.c`), and rdc-usb-dos's driver (`src/dos/rdcuusb.c`). Its WDM driver runs xHCI98's engine, not these cores, and sees nothing of this.

- **4.1 A machine with none of these chips.** No line logged, no configuration read or write added, the same controllers in the same order. The host tests read this (section 6).
- **4.2 A machine with an AMD-8111.** The EHCI is not in `UsbHcs`; its OHCI companions are, with no EHCI linked, and serve every port routed to them. The host's log has the line of section 3.1. A host that matches its own records of the machine's functions (a VxD's device nodes) to the core's controllers finds none for the EHCI; nothing in rdc-usb-windows's VxD requires one for every USB function, as far as read (its `src/vxd/rdcuvxd.c`, `UsbInit`'s caller). On Windows 95 the EHCI's device node, if Windows makes one, has no driver from this project.
- **4.3 A machine with an SB600, an SB700 that section 3.2's condition takes, or a VT6212.** The bit is set at the start, before the hand-off, and the line logged; the controller is then handed off, reset and started as before.
- **4.4 Sleep and resume.** A host that resumes a controller without calling its start again (no host does today; record 0006's power transitions are not built) would have to reapply the fix if the chip's configuration space is lost in the sleep state; whether it is lost was not read. Noted for the record that brings power transitions.
- **4.5 A host that keeps a controller from the core** (record 0014): an EHCI the host keeps is never started, so no fix is applied to it here; the driver that serves it is responsible. A kept SMBus function, which no host keeps today, would be passed over and the SB700's fix not applied.

## 5. Provenance

The code of sections 3.1 and 3.2 is taken from WINUSB 1.2, `src/core/usb.c`, lines 99-100, 104-110, 120-129 and 130-134, at commit `931b07fed072d1234be0c9c70c0760d43a746722`, on the author's grant as recorded in `docs/legal-provenance.md` ("Proceed under your report"); the file carries no notice of its own. It is adapted to the interim seam (`OsPciRead`, `OsPciWrite`, `UsbLog`, the identity in `USB_HC`), with the SMBus function found by a scan instead of WINUSB's list (section 3.3) and two log lines added. Its rows are in `docs/legal-provenance.md`, "Code that has arrived". Linux was read as interface documentation only (identities, revisions); nothing of it is in the code. The SB700's widened condition (question 1) takes from Linux's `usb_amd_hang_symptom_quirk` only the SMBus revisions for which it is true (section 2), a fact, written fresh in `EhciChipFixes`'s test; Linux's GPL code is not copied, and its provenance row says so.

## 6. How it is tested

**No emulator reading is possible.** QEMU emulates none of these chips: its PCI EHCI models are Intel's, `usb-ehci` (82801D, the ICH4) and `ich9-usb-ehci1` and `ich9-usb-ehci2` (`hw/usb/hcd-ehci-pci.c`, `ehci_pci_info`, read in a QEMU source tree at commit `51d078aa193b3e7bd33b7bc829ea56e62d1c6b15`), and no AMD-8111, ATI/AMD SB600 or SB700 SMBus or EHCI, or VIA VT6212 function exists in it (its one VIA USB model is the VT82C686's UHCI); the harness (`tests/harness`) therefore cannot reach any of the new code. No machine with one of them was available. What is tested is the code on host models.

- **`tests/host/test_disc.c`**, extended over its model of configuration space (which gains a function's identity set by the case): an AMD-8111 EHCI with two OHCI companions in its device (the EHCI not in the table; read only at its identity and class, in the written-out trace; never written or mapped; the companions taken with no EHCI linked; the line logged once); the same identity with `RdcUsbDisableControllers` leaving EHCI out (no line); another AMD EHCI identity (1022:7464, taken as before); 1022:7463 at a function whose class is not EHCI (taken as its class says: the rule is the EHCI's).
- **`tests/host/test_ehci_chip.c`**, new: `EhciChipFixes` and `EhciStart` with `src/ehci/hcehci.c` included and `OsPciRead`, `OsPciWrite` and `OsGetConfig` redirected to a model of configuration space (256 bytes per function, functions by bus, device and function, absent ones reading all ones, a host layer that keeps chosen functions by record 0014's rule), and the MMIO model of `test_ehci_stop.c` reduced to what a start needs. Every configuration access is kept in order. Cases: 1002:4386 (53h bit 3 set, the byte's other bits kept, one read and one write of one byte, the line logged; with the bit already set, written again unchanged); 1002:4396 with the SMBus function at revision 3Bh (set), at 3Ah, 10h and 1Fh (set, since question 1's answer), at 39h, 3Ch, 0Fh, 20h, 30h, 40h and 00h (nothing written), absent (the whole scan made, nothing written), on another bus, behind a function the host keeps, and at function 3 of a multi-function device; 1106:3104 at revisions 60h, 65h and 6Fh (4Bh bit 5 set, other bits kept), with bit 5 already set (nothing written, the line says so), and at 5Fh, 70h and 00h (nothing written beyond the revision read); identities beside them (1002:4387, 1106:3038, 8086:293A, 1022:7463 at the start) with no configuration access at all; and `EhciStart` on a 1002:4386 and a 1106:3104, the fix's write made before the first register write of the start and before its BIOS hand-off, the start then succeeding as before.
- **The existing tests** that include `hcehci.c` (`test_irq_ehci.c`, `test_ehci_stop.c`) run as before: their controllers have no identity, so the new function reads nothing.
- **The checks:** `ranges.py check` (the edit of `usbdisc.c`), `arrival.py check --plan src-usbnt.json` (the two regions of `hcehci.c`), the candidate's check, each at 0 differences; the compiles of `scripts/build-usb.ps1` with the four kits (MSVC 6.0 with the NT 4.0 DDK and with the Windows 2000 DDK, WDK 7.1's amd64 compiler, Open Watcom 2), with no new warning and no new unresolved name; the host tests with MSVC 6.0 and Open Watcom 2 (`scripts/test-usb.ps1`).

What was read is recorded in `docs/testing/ehci-chip-fixes.md`.

## 7. The work done

On branch `wt/ehci-quirks`, from `dev` at `d50c455`:

- `7e56e05`: the code. `src/common/usbdisc.c`, the branch of `UsbInit`'s scan (an edit of `ranges.json`); `src/ehci/hcehci.c`, `EhciSmbusRev` and `EhciChipFixes` in one block before `EhciStart`, and their call after `HasCompanions` is set (two regions of `permitted-src.json`); the manifest's and the plan's rows of `hcehci.c`; two rows of `docs/legal-provenance.md`.
- `ff8649e`: the host tests. `tests/host/test_ehci_chip.c`, new; `tests/host/test_disc.c`, three cases; `scripts/test-usb.ps1`; `tests/host/README.md`.
- The readings, in `docs/testing/ehci-chip-fixes.md`: the checks at 0 differences, the compiles with the four kits with no warning, the eleven host tests 0 failures with MSVC 6.0 and Open Watcom 2, ten altered copies of the change each failing a test. No emulator reading, and no reading on a machine with one of the chips.

Where the code and this record's text first differed, the record was brought to the code: `test_ehci_chip.c` also checks 1106:4386 (no access) and a second start of the VT6212 (the bit found set, nothing written).

On branch `wt/ehci-quirks-2`, from `dev` at `6b8fa7a`, after the maintainers' answers:

- `5265ed4`: question 1's answer built. `EhciChipFixes` takes 1002:4386 at any SMBus revision (WINUSB's); 1002:4396 when the SMBus function 1002:4385 reads revision 3Bh (WINUSB's) or 10h-1Fh, 3Ah or 3Bh (Linux's) (section 3.2); the region of `permitted-src.json` and its reason; the manifest's and the plan's rows of `hcehci.c`; the provenance row. `test_ehci_chip.c`: the bit set at SMBus revisions 3Ah, 10h and 1Fh as at 3Bh, and not at 39h, 3Ch, 0Fh, 20h, 30h, 40h and 00h.
- The readings, in `docs/testing/ehci-chip-fixes.md`, "Question 1's union": the checks at 0 differences, the compiles with the four kits with no warning, the eleven host tests 0 failures with MSVC 6.0 and Open Watcom 2, eight altered copies of the condition each failing `test_ehci_chip`. Questions 2 and 3 were answered as built; no code changed for them.

## Questions for the maintainers

1. **Which SB700s get the fix?** WINUSB fixes 1002:4396 when the SMBus function reads revision 3Bh; Linux's `usb_amd_hang_symptom_quirk` (in `pci-quirks.c`, read) is true for SMBus revision 3Ah or 3Bh on an SB700 and for every SB600 (section 2).
   - (a) WINUSB's condition as it stands (built).
   - (b) Linux's predicate as read: 1002:4386 and 1002:4396 when the SMBus function reads 10h-1Fh, 3Ah or 3Bh.
   - (c) Both: WINUSB's, and also 1002:4396 at SMBus revision 3Ah or 10h-1Fh.

   **Recommended: (c).** The bit, by WINUSB's comment, turns off asynchronous schedule park, which costs at most some throughput on a controller that did not need it, while a controller that needed it and lacks it "stops responding"; (c) keeps every machine WINUSB fixes and adds those Linux's predicate names. Neither condition can be checked here against a datasheet or a machine.

   Answered: (c), both (maintainers: "Union of both (Recommended)"), put to them as: "EHCI chip fix for ATI/AMD SB600/SB700: which chips get the configuration bit? WINUSB sets it only on the SB600, and on the SB700 when its SMBus revision is 3Bh. Linux's equivalent covers SMBus revision 3Ah or 3Bh, and any SB600. Per WINUSB's comment, setting the bit costs at most some throughput, while missing it lets the controller hang." The option read: "Set the bit wherever either WINUSB or Linux would. Safer: missing it can hang the controller; setting it only costs some speed." The other options were "WINUSB's condition" (as built) and "Linux's condition". Built: 1002:4386 at any SMBus revision (WINUSB's); 1002:4396 when the SMBus function 1002:4385 reads revision 3Bh (WINUSB's) or 10h-1Fh, 3Ah or 3Bh (Linux's) (section 3.2); `docs/roadmap.md`, question 34.
2. **The AMD-8111's EHCI: left untouched, or quietened?** WINUSB leaves it wholly alone. If the firmware set `CONFIGFLAG` (EHCI 1.0, section 2.3.8), its ports are routed to the EHCI and its OHCI companions see nothing; if the firmware keeps it through the USB legacy support capability, its SMI stays armed.
   - (a) Untouched, as WINUSB (built).
   - (b) The BIOS hand-off and a write of `CONFIGFLAG` 0, then nothing more, so that every port routes to the companions.

   **Recommended: (a)** for now. The erratum behind WINUSB's rule was not read, and what touching the controller does on that chip is not known; (b) would be decided with a reading on such a machine.

   Answered: (a), untouched, as built (maintainers: "Leave it untouched (Recommended)"), put to them as: "AMD-8111: its EHCI is never used (a chip erratum). Should the core still take it from the BIOS and route every port to the USB 1.1 companions?" The other option was "Hand off and route to companions". `docs/roadmap.md`, question 34.
3. **The SMBus function found by the start's own scan** (section 3.3), in place of a list discovery would keep for it.
   - (a) The start's scan, only on 1002:4396 (built).
   - (b) Discovery records the SMBus revision as it scans, and the EHCI start reads it: no second scan, but `src/common` then carries part of a chip fix the maintainers placed in `src/ehci`.

   **Recommended: (a)**, which keeps the split the maintainers chose and costs nothing on any other machine.

   Answered: (a), the start's scan, as built (maintainers: "Start scans for it (Recommended)"), put to them as: "SB700 fix: how does the EHCI start find the SMBus function's revision?" The other option was "Discovery records it". `docs/roadmap.md`, question 34.

### Answers adopted for the work

1. (a), WINUSB's condition, as task 3.15 says; open to the maintainers.
2. (a), untouched, as WINUSB; open to the maintainers.
3. (a), the start's scan; open to the maintainers.

The maintainers have since answered all three, entered beside each question above: question 1 with (c), which replaces the (a) adopted here and is built (section 7); questions 2 and 3 with the answers adopted here.
